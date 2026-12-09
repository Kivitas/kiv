// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
#ifndef KIV_JIT_JIT_H
#define KIV_JIT_JIT_H

#include <cstddef>
#include <cstdint>
#include <ostream>
#include <utility>
#include <vector>

#include "value.h"

namespace kiv {

// Compiles hot bytecode regions to native code.
//
// A region starts at a bytecode offset and runs forward through integer
// operations only: PUSH_INT, LOAD_LOCAL, STORE_LOCAL, arithmetic, comparisons,
// NEG, NOT, POP, PRINT, JUMP and JUMP_IF_FALSE. Jumps inside the region become
// native jumps; jumps out of it, and any other opcode, end the region by
// returning to the interpreter at that offset.
//
// A region is compiled once its start has been reached `threshold` times with
// an empty operand stack. Before each run, the locals it touches are checked to
// hold integers, which keeps the native code type-safe without deoptimization.
//
// Only x86-64 and AArch64 Linux builds have a real JIT (KIV_ENABLE_JIT).
// Elsewhere supported() is false and try_run() never succeeds.
class JitCache {
public:
    explicit JitCache(uint32_t threshold);
    ~JitCache();

    JitCache(const JitCache&) = delete;
    JitCache& operator=(const JitCache&) = delete;

    static bool supported();

    // Drops all compiled code and prepares for a chunk of len bytes.
    void reset(size_t len);

    // Cheap pre-check for the interpreter's hot path: false when try_run
    // could not do anything at ip, so the call can be skipped.
    bool may_run(size_t ip) const {
        if (ip >= regions_.size()) {
            return false;
        }
        const Region& r = regions_[ip];
        return r.entry != nullptr || !r.attempted;
    }

    // Called at a statement boundary with the current frame's locals. If a
    // region starts at ip and its checks pass, runs it and stores the offset
    // where the interpreter resumes. Returns false when the interpreter should
    // execute the instruction itself.
    bool try_run(const uint8_t* code, size_t len, size_t ip, Value* locals, size_t nlocals,
                 std::ostream& out, size_t& resume_ip);

    size_t compiled_regions() const { return compiled_; }

private:
    struct Region {
        uint32_t hits = 0;
        bool attempted = false;
        void* entry = nullptr;        // null: not compiled
        std::vector<uint32_t> slots;  // locals the region reads or writes; all must hold ints
    };

    void compile(const uint8_t* code, size_t len, size_t ip, Region& region);
    void* install(const std::vector<uint8_t>& machine_code);

    uint32_t threshold_;
    std::vector<Region> regions_;                      // indexed by bytecode offset
    std::vector<std::pair<void*, size_t>> mappings_;   // executable pages, for unmapping
    size_t compiled_ = 0;
};

} // namespace kiv

#endif // KIV_JIT_JIT_H
