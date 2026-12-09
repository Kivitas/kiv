// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
//
// Translates hand-assembled bytecode with the emitter for this host and runs
// the result through the real trampoline. This checks the translator's jumps,
// locals, exits and print calls, including the stack alignment that print
// depends on. Runs only on the architecture the host is built for.

#include <sys/mman.h>
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <stdexcept>
#include <vector>

#include <kiv/opcodes.h>

#include "codegen.h"
#include "translate.h"
#include "value.h"

// Defined in the trampoline for this architecture.
extern "C" int64_t kiv_jit_call(const void* entry, void* locals, void* out);

// The print helper the generated code calls.
extern "C" void kiv_test_print(void* out, int64_t v) {
    *static_cast<std::ostringstream*>(out) << v << '\n';
}

namespace {

using namespace kiv;

int failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        ++failures;
        std::printf("FAIL %s\n", what);
    }
}

// Tiny bytecode assembler for the tests.
struct Asm {
    std::vector<uint8_t> b;

    size_t pos() const { return b.size(); }
    void op(uint8_t o) { b.push_back(o); }
    void u32(uint32_t v) {
        for (int k = 0; k < 4; ++k) {
            b.push_back(static_cast<uint8_t>(v >> (8 * k)));
        }
    }
    void push(int64_t v) {
        op(KIV_OP_PUSH_INT);
        for (int k = 0; k < 8; ++k) {
            b.push_back(static_cast<uint8_t>(static_cast<uint64_t>(v) >> (8 * k)));
        }
    }
    void with_slot(uint8_t o, uint32_t slot) {
        op(o);
        u32(slot);
    }
    void patch(size_t at, uint32_t v) {
        for (int k = 0; k < 4; ++k) {
            b[at + static_cast<size_t>(k)] = static_cast<uint8_t>(v >> (8 * k));
        }
    }
};

// Copies code into executable memory.
struct ExecBlock {
    void* mem = nullptr;
    size_t size = 0;

    explicit ExecBlock(const std::vector<uint8_t>& code) {
        const size_t page = static_cast<size_t>(sysconf(_SC_PAGESIZE));
        size = (code.size() + page - 1) / page * page;
        mem = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mem == MAP_FAILED) {
            throw std::runtime_error("mmap failed");
        }
        std::memcpy(mem, code.data(), code.size());
        if (mprotect(mem, size, PROT_READ | PROT_EXEC) != 0) {
            throw std::runtime_error("mprotect failed");
        }
        auto* begin = static_cast<char*>(mem);
        __builtin___clear_cache(begin, begin + code.size());
    }
    ~ExecBlock() { munmap(mem, size); }
};

struct RunResult {
    bool translated = false;
    size_t resume = 0;
    std::string output;
    std::vector<uint32_t> slots;
    std::vector<Value> locals;
};

// Translates the region at `start` and, if that succeeds, runs it.
RunResult run_region(const std::vector<uint8_t>& code, size_t start, size_t nlocals) {
    RunResult r;
    jit::Emitter* em_ptr = nullptr;
#if defined(__aarch64__)
    jit::A64Emitter em;
#else
    jit::X64Emitter em;
#endif
    em_ptr = &em;
    r.translated = jit::translate(*em_ptr, code.data(), code.size(), start, r.slots,
                                  reinterpret_cast<uintptr_t>(&kiv_test_print));
    if (!r.translated) {
        return r;
    }
    ExecBlock block(em.code);
    r.locals.assign(nlocals, Value::Int(0));
    std::ostringstream out;
    r.resume = static_cast<size_t>(kiv_jit_call(block.mem, r.locals.data(), &out));
    r.output = out.str();
    return r;
}

void sum_loop() {
    // sum = 0; i = 0; while i < 10 { sum = sum + i; i = i + 1; } print sum;
    Asm a;
    a.op(KIV_OP_ENTER);
    a.u32(2);
    a.push(0);
    a.with_slot(KIV_OP_STORE_LOCAL, 0);
    a.push(0);
    a.with_slot(KIV_OP_STORE_LOCAL, 1);
    const size_t loop = a.pos();
    a.with_slot(KIV_OP_LOAD_LOCAL, 1);
    a.push(10);
    a.op(KIV_OP_LT);
    a.op(KIV_OP_JUMP_IF_FALSE);
    const size_t to_end = a.pos();
    a.u32(0);
    a.with_slot(KIV_OP_LOAD_LOCAL, 0);
    a.with_slot(KIV_OP_LOAD_LOCAL, 1);
    a.op(KIV_OP_ADD);
    a.with_slot(KIV_OP_STORE_LOCAL, 0);
    a.with_slot(KIV_OP_LOAD_LOCAL, 1);
    a.push(1);
    a.op(KIV_OP_ADD);
    a.with_slot(KIV_OP_STORE_LOCAL, 1);
    a.op(KIV_OP_JUMP);
    a.u32(static_cast<uint32_t>(loop));
    const size_t end = a.pos();
    a.patch(to_end, static_cast<uint32_t>(end));
    a.with_slot(KIV_OP_LOAD_LOCAL, 0);
    a.op(KIV_OP_PRINT);
    const size_t halt = a.pos();
    a.op(KIV_OP_HALT);

    RunResult r = run_region(a.b, loop, 2);
    check(r.translated, "sum loop translates");
    check(r.resume == halt, "sum loop resumes at HALT");
    check(r.output == "45\n", "sum loop prints 45");
    check(r.locals.size() == 2 && r.locals[0].i == 45 && r.locals[1].i == 10,
          "sum loop leaves sum=45 and i=10 in the locals");
    check(r.slots == std::vector<uint32_t>({0, 1}), "sum loop reports slots 0 and 1");
}

void print_alignment() {
    // Prints with 2, 1 and 0 other values pending on the native stack, so the
    // helper call is made with and without padding.
    Asm a;
    a.push(7);
    a.push(8);
    a.push(9);
    a.op(KIV_OP_PRINT);  // 2 pending: padded
    a.op(KIV_OP_PRINT);  // 1 pending
    a.push(5);
    a.op(KIV_OP_PRINT);  // 1 pending
    a.op(KIV_OP_PRINT);  // 0 pending: padded
    const size_t halt = a.pos();
    a.op(KIV_OP_HALT);

    RunResult r = run_region(a.b, 0, 0);
    check(r.translated, "print sequence translates");
    check(r.resume == halt, "print sequence resumes at HALT");
    check(r.output == "9\n8\n5\n7\n", "print sequence prints 9 8 5 7");
}

void arithmetic_and_comparison() {
    // print (2 * 3 - 10) < 0 == 1 ; (3 - 4 -> -1) ; !0 ; -(7)
    Asm a;
    a.push(2);
    a.push(3);
    a.op(KIV_OP_MUL);
    a.push(10);
    a.op(KIV_OP_SUB);
    a.push(0);
    a.op(KIV_OP_LT);  // (6 - 10) < 0 -> 1
    a.op(KIV_OP_PRINT);
    a.push(3);
    a.push(4);
    a.op(KIV_OP_SUB);
    a.op(KIV_OP_PRINT);  // -1
    a.push(0);
    a.op(KIV_OP_NOT);
    a.op(KIV_OP_PRINT);  // 1
    a.push(7);
    a.op(KIV_OP_NEG);
    a.op(KIV_OP_PRINT);  // -7
    const size_t halt = a.pos();
    a.op(KIV_OP_HALT);

    RunResult r = run_region(a.b, 0, 0);
    check(r.translated, "arithmetic translates");
    check(r.resume == halt, "arithmetic resumes at HALT");
    check(r.output == "1\n-1\n1\n-7\n", "arithmetic prints 1 -1 1 -7");
}

void rejects_unsupported_regions() {
    // A region must start at a supported opcode, so HALT alone is rejected.
    {
        Asm a;
        a.op(KIV_OP_HALT);
        check(!run_region(a.b, 0, 0).translated, "HALT alone is not a region");
    }
    // A string push is outside the integer subset.
    {
        Asm a;
        a.op(KIV_OP_PUSH_STR);
        a.u32(1);
        a.b.push_back('x');
        a.op(KIV_OP_PRINT);
        check(!run_region(a.b, 0, 0).translated, "string literal is not a region start");
    }
    // A condition must be the only pending value when it is tested.
    {
        Asm a;
        a.push(1);
        a.push(1);
        a.op(KIV_OP_JUMP_IF_FALSE);
        a.u32(0);
        check(!run_region(a.b, 0, 0).translated, "jump with two pending values is rejected");
    }
}

} // namespace

int main() {
    sum_loop();
    print_alignment();
    arithmetic_and_comparison();
    rejects_unsupported_regions();
    if (failures == 0) {
        std::printf("jit: translated regions run correctly\n");
    }
    return failures;
}
