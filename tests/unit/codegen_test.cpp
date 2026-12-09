// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
//
// Checks the JIT's machine-code encodings. The AArch64 words were produced by
// LLVM's assembler (llvm-mc -show-encoding) for the same instructions, so the
// emitter is checked against an independent implementation. The x86-64 bytes
// were checked against the GNU disassembler.
//
// Each check prints a line on failure; the exit status is the number of failures.

#include <cstdint>
#include <cstdio>
#include <vector>

#include <kiv/opcodes.h>

#include "codegen.h"

namespace {

int failures = 0;

void expect_bytes(const char* what, const std::vector<uint8_t>& got,
                  const std::vector<uint8_t>& want) {
    if (got == want) {
        return;
    }
    ++failures;
    std::printf("FAIL %s\n  got  ", what);
    for (uint8_t b : got) {
        std::printf("%02x ", b);
    }
    std::printf("\n  want ");
    for (uint8_t b : want) {
        std::printf("%02x ", b);
    }
    std::printf("\n");
}

// Little-endian bytes of 32-bit instruction words.
std::vector<uint8_t> words(std::initializer_list<uint32_t> ws) {
    std::vector<uint8_t> out;
    for (uint32_t w : ws) {
        for (int k = 0; k < 4; ++k) {
            out.push_back(static_cast<uint8_t>(w >> (8 * k)));
        }
    }
    return out;
}

void a64_single_instructions() {
    using kiv::jit::A64Emitter;
    // prologue: mov x19, x0 ; mov x20, x1
    {
        A64Emitter e;
        e.prologue();
        expect_bytes("a64 prologue", e.code, words({0xAA0003F3, 0xAA0103F4, 0xAA1E03F5}));
    }
    // push 1: movz x9, #1 ; str x9, [sp, #-16]!
    {
        A64Emitter e;
        e.push_int(1);
        expect_bytes("a64 push_int(1)", e.code, words({0xD2800029, 0xF81F0FE9}));
    }
    // Two non-zero half-words: movz for the low one, movk lsl #16 for the next.
    {
        A64Emitter e;
        e.push_int(0x0000'0000'5678'1234LL);
        expect_bytes("a64 push_int(0x56781234)", e.code,
                     words({0xD2824689, 0xF2AACF09, 0xF81F0FE9}));
    }
    // local slot 0 is at byte offset 8, so the scaled offset is 1.
    {
        A64Emitter e;
        e.load_local(0);
        expect_bytes("a64 load_local(0)", e.code, words({0xF9400669, 0xF81F0FE9}));
    }
    {
        A64Emitter e;
        e.store_local(0);
        expect_bytes("a64 store_local(0)", e.code, words({0xF84107E9, 0xF9000669}));
    }
    {
        A64Emitter e;
        e.drop();
        expect_bytes("a64 drop", e.code, words({0xF84107E9}));
    }
    // binary ops: pop b (x10), pop a (x9), op, push
    {
        A64Emitter e;
        e.binary(KIV_OP_ADD);
        expect_bytes("a64 add", e.code,
                     words({0xF84107EA, 0xF84107E9, 0x8B0A0129, 0xF81F0FE9}));
    }
    {
        A64Emitter e;
        e.binary(KIV_OP_SUB);
        expect_bytes("a64 sub", e.code,
                     words({0xF84107EA, 0xF84107E9, 0xCB0A0129, 0xF81F0FE9}));
    }
    {
        A64Emitter e;
        e.binary(KIV_OP_MUL);
        expect_bytes("a64 mul", e.code,
                     words({0xF84107EA, 0xF84107E9, 0x9B0A7D29, 0xF81F0FE9}));
    }
    // comparisons: cmp then cset with the inverted condition
    struct Cmp {
        uint8_t op;
        uint32_t cset;
        const char* name;
    };
    const Cmp cmps[] = {
        {KIV_OP_EQ, 0x9A9F17E9, "eq"}, {KIV_OP_NE, 0x9A9F07E9, "ne"},
        {KIV_OP_LT, 0x9A9FA7E9, "lt"}, {KIV_OP_LE, 0x9A9FC7E9, "le"},
        {KIV_OP_GT, 0x9A9FD7E9, "gt"}, {KIV_OP_GE, 0x9A9FB7E9, "ge"},
    };
    for (const Cmp& c : cmps) {
        A64Emitter e;
        e.binary(c.op);
        expect_bytes(c.name, e.code,
                     words({0xF84107EA, 0xF84107E9, 0xEB0A013F, c.cset, 0xF81F0FE9}));
    }
    // unary: neg is sub x9, xzr, x9 ; not is cmp x9, xzr ; cset eq
    {
        A64Emitter e;
        e.unary(KIV_OP_NEG);
        expect_bytes("a64 neg", e.code, words({0xF84107E9, 0xCB0903E9, 0xF81F0FE9}));
    }
    {
        A64Emitter e;
        e.unary(KIV_OP_NOT);
        expect_bytes("a64 not", e.code,
                     words({0xF84107E9, 0xEB1F013F, 0x9A9F17E9, 0xF81F0FE9}));
    }
    // print: pop x1 ; mov x0, x20 ; movz x9, helper ; blr x9 (helper is 0x1234 here)
    {
        A64Emitter e;
        e.print_int(0, 0x1234);
        expect_bytes("a64 print_int", e.code,
                     words({0xF84107E1, 0xAA1403E0, 0xD2824689, 0xD63F0120}));
    }
    {
        A64Emitter e;
        e.exit_with(7);
        expect_bytes("a64 exit_with(7)", e.code, words({0xD28000E0, 0xAA1503FE, 0xD65F03C0}));
    }
}

void a64_jumps() {
    using kiv::jit::A64Emitter;
    // b to a forward target: the word is b with imm26 = (target - at) / 4
    {
        A64Emitter e;
        auto f = e.jump();  // at offset 0
        e.exit_with(0);     // movz at 4, ret at 8
        e.patch(f, 8);      // imm26 = (8 - 0) / 4 = 2

        expect_bytes("a64 b forward", std::vector<uint8_t>(e.code.begin(), e.code.begin() + 4),
                     words({0x14000002}));
    }
    // cbz x9 to a backward target at offset 0: the branch word sits at f.at, so
    // imm19 = (0 - f.at) / 4, which is negative.
    {
        A64Emitter e;
        e.prologue();
        e.push_int(0);  // two words
        auto f = e.jump_if_zero();
        e.patch(f, 0);
        const uint32_t w = e.code[f.at] | (e.code[f.at + 1] << 8) | (e.code[f.at + 2] << 16) |
                           (static_cast<uint32_t>(e.code[f.at + 3]) << 24);
        const int64_t imm = (0 - static_cast<int64_t>(f.at)) / 4;
        const uint32_t want = 0xB4000009u | ((static_cast<uint32_t>(imm) & 0x7FFFFu) << 5);
        if (w != want) {
            ++failures;
            std::printf("FAIL a64 cbz backward: got %08x want %08x\n", w, want);
        }
    }
}

void x64_spot_checks() {
    using kiv::jit::X64Emitter;
    {
        X64Emitter e;
        e.prologue();
        expect_bytes("x64 prologue", e.code,
                     {0x48, 0x89, 0xFB, 0x49, 0x89, 0xF4});  // mov rbx, rdi ; mov r12, rsi
    }
    {
        X64Emitter e;
        e.load_local(0);
        expect_bytes("x64 load_local(0)", e.code,
                     {0x48, 0x8B, 0x83, 0x08, 0x00, 0x00, 0x00, 0x50});
    }
    {
        X64Emitter e;
        e.binary(KIV_OP_LT);
        expect_bytes("x64 lt", e.code,
                     {0x59, 0x58, 0x48, 0x39, 0xC8, 0x0F, 0x9C, 0xC0, 0x0F, 0xB6, 0xC0, 0x50});
    }
    {
        X64Emitter e;
        auto f = e.jump();
        e.patch(f, 5);  // jmp rel32 to the byte after the 5-byte instruction is 0
        expect_bytes("x64 jmp to next", e.code, {0xE9, 0x00, 0x00, 0x00, 0x00});
    }
}

} // namespace

int main() {
    a64_single_instructions();
    a64_jumps();
    x64_spot_checks();
    if (failures == 0) {
        std::printf("codegen: all encodings match\n");
    }
    return failures;
}
