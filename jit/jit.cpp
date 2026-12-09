// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
#include "jit.h"

#include <kiv/opcodes.h>

#include <algorithm>
#include <memory>
#include <unordered_map>

#include "bytecode.h"
#include "codegen.h"
#include "translate.h"

#if defined(KIV_ENABLE_JIT)

#include <sys/mman.h>
#include <unistd.h>

#include <cstring>
#include <ostream>
#include <stdexcept>

// Implemented in the trampoline for each architecture (jit/trampoline_*.S).
extern "C" int64_t kiv_jit_call(const void* entry, void* locals, void* out);

// Called from generated code to print an integer. Exceptions must not unwind
// through the generated frames, so they are caught here.
extern "C" void kiv_jit_print_int(void* out, int64_t v) {
    try {
        *static_cast<std::ostream*>(out) << v << '\n';
    } catch (...) {
    }
}

namespace kiv {

namespace {

std::unique_ptr<jit::Emitter> make_emitter() {
#if defined(__x86_64__)
    return std::make_unique<jit::X64Emitter>();
#else
    return std::make_unique<jit::A64Emitter>();
#endif
}

} // namespace

JitCache::JitCache(uint32_t threshold) : threshold_(threshold) {}

JitCache::~JitCache() { reset(0); }

bool JitCache::supported() { return true; }

void JitCache::reset(size_t len) {
    for (const auto& m : mappings_) {
        munmap(m.first, m.second);
    }
    mappings_.clear();
    regions_.assign(len, Region{});
    compiled_ = 0;
}

void JitCache::compile(const uint8_t* code, size_t len, size_t ip, Region& region) {
    std::unique_ptr<jit::Emitter> em = make_emitter();
    std::vector<uint32_t> slots;
    const auto helper = reinterpret_cast<uintptr_t>(&kiv_jit_print_int);
    if (!jit::translate(*em, code, len, ip, slots, helper)) {
        return;
    }
    region.entry = install(em->code);
    region.slots = std::move(slots);
    ++compiled_;
}

// Copies machine code into fresh pages and makes them executable. The pages
// are never writable and executable at the same time (W^X).
void* JitCache::install(const std::vector<uint8_t>& machine_code) {
    const size_t page = static_cast<size_t>(sysconf(_SC_PAGESIZE));
    const size_t size = (machine_code.size() + page - 1) / page * page;

    void* mem = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mem == MAP_FAILED) {
        throw std::runtime_error("jit: mmap failed");
    }
    std::memcpy(mem, machine_code.data(), machine_code.size());
    if (mprotect(mem, size, PROT_READ | PROT_EXEC) != 0) {
        munmap(mem, size);
        throw std::runtime_error("jit: mprotect failed");
    }
    // AArch64 has separate instruction and data caches; make the new code visible.
    auto* begin = static_cast<char*>(mem);
    __builtin___clear_cache(begin, begin + machine_code.size());
    mappings_.emplace_back(mem, size);
    return mem;
}

bool JitCache::try_run(const uint8_t* code, size_t len, size_t ip, Value* locals, size_t nlocals,
                       std::ostream& out, size_t& resume_ip) {
    if (ip >= regions_.size()) {
        return false;
    }
    Region& region = regions_[ip];
    if (region.entry == nullptr) {
        if (region.attempted || ++region.hits < threshold_) {
            return false;
        }
        region.attempted = true;
        compile(code, len, ip, region);
        if (region.entry == nullptr) {
            return false;
        }
    }
    // The native code writes payloads only, so every local it touches must
    // already hold an integer.
    for (uint32_t slot : region.slots) {
        if (slot >= nlocals || locals[slot].tag != Tag::Int) {
            return false;
        }
    }
    resume_ip = static_cast<size_t>(kiv_jit_call(region.entry, locals, &out));
    return true;
}

} // namespace kiv

#else // !KIV_ENABLE_JIT

namespace kiv {

JitCache::JitCache(uint32_t threshold) : threshold_(threshold) {}
JitCache::~JitCache() = default;

bool JitCache::supported() { return false; }

void JitCache::reset(size_t) {}

bool JitCache::try_run(const uint8_t*, size_t, size_t, Value*, size_t, std::ostream&, size_t&) {
    return false;
}

} // namespace kiv

#endif // KIV_ENABLE_JIT
