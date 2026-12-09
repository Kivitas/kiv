// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
//
// Machine-code emitters for the JIT. Both backends are plain byte writers, so
// they compile on every host; only jit.cpp decides which one runs.
//
// Generated code calling convention (identical on both architectures):
//   entry(locals, out): the locals pointer and the output stream are passed in
//   the first two argument registers and kept in callee-saved registers for the
//   whole region (x86-64: rbx and r12; AArch64: x19 and x20).
//   The value stack of the region lives on the machine stack.
//   The region returns the bytecode offset where the interpreter resumes.
//   On AArch64 the return address is kept in x21 while the region runs.
#ifndef KIV_JIT_CODEGEN_H
#define KIV_JIT_CODEGEN_H

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <vector>

#include <kiv/opcodes.h>

namespace kiv {
namespace jit {

// A jump whose destination is not known yet. `at` is where the bytes to patch start.
struct Fixup {
    size_t at;
    bool conditional;
};

// Each Value is 16 bytes: a tag, then the 8-byte payload at offset 8.
constexpr int32_t kLocalStride = 16;
constexpr int32_t kLocalPayload = 8;

class Emitter {
public:
    virtual ~Emitter() = default;

    std::vector<uint8_t> code;

    size_t here() const { return code.size(); }

    // Whether slot can be addressed by a load or store in this backend.
    virtual bool can_address_local(uint32_t slot) const = 0;

    virtual void prologue() = 0;
    virtual void push_int(int64_t v) = 0;
    virtual void drop() = 0;                       // discard the top value
    virtual void load_local(uint32_t slot) = 0;    // push the local's payload
    virtual void store_local(uint32_t slot) = 0;   // pop into the local's payload
    virtual void binary(uint8_t op) = 0;           // pop b, pop a, push a op b
    virtual void unary(uint8_t op) = 0;            // pop a, push op a
    // Pop the top value and print it with helper(out, value). `pending` is the
    // number of values still on the native stack, which decides stack alignment.
    virtual void print_int(size_t pending, uintptr_t helper) = 0;
    virtual Fixup jump() = 0;
    virtual Fixup jump_if_zero() = 0;              // pops the condition
    virtual void patch(const Fixup& f, size_t target) = 0;
    // Return `ip` to the interpreter. Only valid with an empty value stack.
    virtual void exit_with(uint64_t ip) = 0;

protected:
    void put8(uint8_t b) { code.push_back(b); }
    void put_bytes(std::initializer_list<uint8_t> bs) { code.insert(code.end(), bs); }
    void put32(uint32_t v) {
        for (int k = 0; k < 4; ++k) {
            put8(static_cast<uint8_t>(v >> (8 * k)));
        }
    }
    void put64(uint64_t v) {
        for (int k = 0; k < 8; ++k) {
            put8(static_cast<uint8_t>(v >> (8 * k)));
        }
    }
    void patch32(size_t at, uint32_t v) {
        for (int k = 0; k < 4; ++k) {
            code[at + static_cast<size_t>(k)] = static_cast<uint8_t>(v >> (8 * k));
        }
    }
    uint32_t read32(size_t at) const {
        return static_cast<uint32_t>(code[at]) | (static_cast<uint32_t>(code[at + 1]) << 8) |
               (static_cast<uint32_t>(code[at + 2]) << 16) |
               (static_cast<uint32_t>(code[at + 3]) << 24);
    }
};

// ---------------------------------------------------------------- x86-64

class X64Emitter final : public Emitter {
public:
    bool can_address_local(uint32_t slot) const override {
        return slot < (1u << 27);  // displacement is a signed 32-bit value
    }

    void prologue() override {
        put_bytes({0x48, 0x89, 0xFB});  // mov rbx, rdi    (locals)
        put_bytes({0x49, 0x89, 0xF4});  // mov r12, rsi    (out)
    }

    void push_int(int64_t v) override {
        put_bytes({0x48, 0xB8});  // mov rax, imm64
        put64(static_cast<uint64_t>(v));
        put8(0x50);  // push rax
    }

    void drop() override { put8(0x58); }  // pop rax

    void load_local(uint32_t slot) override {
        put_bytes({0x48, 0x8B, 0x83});  // mov rax, [rbx + disp32]
        put32(disp(slot));
        put8(0x50);  // push rax
    }

    void store_local(uint32_t slot) override {
        put8(0x58);                     // pop rax
        put_bytes({0x48, 0x89, 0x83});  // mov [rbx + disp32], rax
        put32(disp(slot));
    }

    void binary(uint8_t op) override {
        put_bytes({0x59, 0x58});  // pop rcx (b) ; pop rax (a)
        switch (op) {
            case KIV_OP_ADD:
                put_bytes({0x48, 0x01, 0xC8});  // add rax, rcx
                break;
            case KIV_OP_SUB:
                put_bytes({0x48, 0x29, 0xC8});  // sub rax, rcx
                break;
            case KIV_OP_MUL:
                put_bytes({0x48, 0x0F, 0xAF, 0xC1});  // imul rax, rcx
                break;
            default: {
                put_bytes({0x48, 0x39, 0xC8});  // cmp rax, rcx
                put8(0x0F);
                put8(setcc(op));
                put_bytes({0xC0});              // setcc al
                put_bytes({0x0F, 0xB6, 0xC0});  // movzx eax, al
                break;
            }
        }
        put8(0x50);  // push rax
    }

    void unary(uint8_t op) override {
        put8(0x58);  // pop rax
        if (op == KIV_OP_NEG) {
            put_bytes({0x48, 0xF7, 0xD8});  // neg rax
        } else {
            put_bytes({0x48, 0x85, 0xC0});  // test rax, rax
            put_bytes({0x0F, 0x94, 0xC0});  // sete al
            put_bytes({0x0F, 0xB6, 0xC0});  // movzx eax, al
        }
        put8(0x50);  // push rax
    }

    void print_int(size_t pending, uintptr_t helper) override {
        put8(0x5E);  // pop rsi (value)
        // At region entry rsp is 8 (mod 16). Each pending value moves it by 8,
        // so the call needs an extra 8 bytes of padding when pending is even.
        const bool pad = pending % 2 == 0;
        if (pad) {
            put_bytes({0x48, 0x83, 0xEC, 0x08});  // sub rsp, 8
        }
        put_bytes({0x4C, 0x89, 0xE7});  // mov rdi, r12    (out)
        put_bytes({0x48, 0xB8});        // mov rax, imm64
        put64(static_cast<uint64_t>(helper));
        put_bytes({0xFF, 0xD0});  // call rax
        if (pad) {
            put_bytes({0x48, 0x83, 0xC4, 0x08});  // add rsp, 8
        }
    }

    Fixup jump() override {
        put8(0xE9);  // jmp rel32
        const size_t at = here();
        put32(0);
        return Fixup{at, false};
    }

    Fixup jump_if_zero() override {
        put_bytes({0x58});              // pop rax
        put_bytes({0x48, 0x85, 0xC0});  // test rax, rax
        put_bytes({0x0F, 0x84});        // jz rel32
        const size_t at = here();
        put32(0);
        return Fixup{at, true};
    }

    void patch(const Fixup& f, size_t target) override {
        const int64_t rel = static_cast<int64_t>(target) - static_cast<int64_t>(f.at + 4);
        patch32(f.at, static_cast<uint32_t>(static_cast<int32_t>(rel)));
    }

    void exit_with(uint64_t ip) override {
        put_bytes({0x48, 0xB8});  // mov rax, imm64
        put64(ip);
        put8(0xC3);  // ret
    }

private:
    static uint32_t disp(uint32_t slot) {
        return slot * static_cast<uint32_t>(kLocalStride) + static_cast<uint32_t>(kLocalPayload);
    }

    static uint8_t setcc(uint8_t op) {
        switch (op) {
            case KIV_OP_EQ:
                return 0x94;  // sete
            case KIV_OP_NE:
                return 0x95;  // setne
            case KIV_OP_LT:
                return 0x9C;  // setl
            case KIV_OP_LE:
                return 0x9E;  // setle
            case KIV_OP_GT:
                return 0x9F;  // setg
            default:
                return 0x9D;  // setge
        }
    }
};

// ---------------------------------------------------------------- AArch64

// Registers: x9, x10 are scratch; x19 holds the locals pointer and x20 the
// output stream. The value stack uses 16-byte slots on sp, which keeps sp
// aligned at every instruction.
class A64Emitter final : public Emitter {
public:
    bool can_address_local(uint32_t slot) const override {
        // LDR/STR scaled 12-bit offset: (slot * 16 + 8) / 8 must fit in 12 bits.
        return slot < 2047;
    }

    void prologue() override {
        word(0xAA0003F3);  // mov x19, x0   (locals)
        word(0xAA0103F4);  // mov x20, x1   (out)
        // Keep the caller's return address: print calls overwrite x30 with blr.
        word(0xAA1E03F5);  // mov x21, x30
    }

    void push_int(int64_t v) override {
        load_imm(9, static_cast<uint64_t>(v));
        word(kPushX9);
    }

    void drop() override { word(kPopX9); }

    void load_local(uint32_t slot) override {
        word(0xF9400000 | (local_index(slot) << 10) | (19u << 5) | 9u);  // ldr x9, [x19, #off]
        word(kPushX9);
    }

    void store_local(uint32_t slot) override {
        word(kPopX9);
        word(0xF9000000 | (local_index(slot) << 10) | (19u << 5) | 9u);  // str x9, [x19, #off]
    }

    void binary(uint8_t op) override {
        word(kPopX10);  // b
        word(kPopX9);   // a
        switch (op) {
            case KIV_OP_ADD:
                word(0x8B0A0129);  // add x9, x9, x10
                break;
            case KIV_OP_SUB:
                word(0xCB0A0129);  // sub x9, x9, x10
                break;
            case KIV_OP_MUL:
                word(0x9B0A7D29);  // madd x9, x9, x10, xzr
                break;
            default:
                word(0xEB0A013F);                        // cmp x9, x10
                word(0x9A9F07E9 | (inverse(op) << 12));  // cset x9, cond
                break;
        }
        word(kPushX9);
    }

    void unary(uint8_t op) override {
        word(kPopX9);
        if (op == KIV_OP_NEG) {
            word(0xCB0903E9);  // sub x9, xzr, x9
        } else {
            word(0xEB1F013F);                 // cmp x9, xzr
            word(0x9A9F17E9);                 // cset x9, eq
        }
        word(kPushX9);
    }

    void print_int(size_t pending, uintptr_t helper) override {
        (void)pending;  // sp stays 16-byte aligned, so no padding is needed
        word(0xF84107E1);  // ldr x1, [sp], #16   (value)
        word(0xAA1403E0);  // mov x0, x20         (out)
        load_imm(9, static_cast<uint64_t>(helper));
        word(0xD63F0120);  // blr x9
    }

    Fixup jump() override {
        const size_t at = here();
        word(0x14000000);  // b (offset patched later)
        return Fixup{at, false};
    }

    Fixup jump_if_zero() override {
        word(kPopX9);
        const size_t at = here();
        word(0xB4000009);  // cbz x9 (offset patched later)
        return Fixup{at, true};
    }

    void patch(const Fixup& f, size_t target) override {
        const int64_t words = (static_cast<int64_t>(target) - static_cast<int64_t>(f.at)) / 4;
        if (f.conditional) {
            patch32(f.at, read32(f.at) | ((static_cast<uint32_t>(words) & 0x7FFFFu) << 5));
        } else {
            patch32(f.at, read32(f.at) | (static_cast<uint32_t>(words) & 0x3FFFFFFu));
        }
    }

    void exit_with(uint64_t ip) override {
        load_imm(0, ip);
        word(0xAA1503FE);  // mov x30, x21
        word(0xD65F03C0);  // ret
    }

private:
    static constexpr uint32_t kPushX9 = 0xF81F0FE9;   // str x9, [sp, #-16]!
    static constexpr uint32_t kPopX9 = 0xF84107E9;    // ldr x9, [sp], #16
    static constexpr uint32_t kPopX10 = 0xF84107EA;   // ldr x10, [sp], #16

    void word(uint32_t w) { put32(w); }

    static uint32_t local_index(uint32_t slot) {
        return slot * 2u + 1u;  // (slot * 16 + 8) / 8, the scaled offset
    }

    // Condition code that makes cset produce 1 when `op` holds. cset is encoded
    // as csinc with the inverted condition.
    static uint32_t inverse(uint8_t op) {
        switch (op) {
            case KIV_OP_EQ:
                return 1;   // ne
            case KIV_OP_NE:
                return 0;   // eq
            case KIV_OP_LT:
                return 10;  // ge
            case KIV_OP_LE:
                return 12;  // gt
            case KIV_OP_GT:
                return 13;  // le
            default:
                return 11;  // lt (KIV_OP_GE)
        }
    }

    // Loads a 64-bit constant into register `rd`: movz for the low half-word,
    // then movk for each non-zero higher half-word.
    void load_imm(uint32_t rd, uint64_t v) {
        word(0xD2800000u | (static_cast<uint32_t>(v & 0xFFFF) << 5) | rd);  // movz
        for (uint32_t hw = 1; hw < 4; ++hw) {
            const uint32_t chunk = static_cast<uint32_t>((v >> (16 * hw)) & 0xFFFF);
            if (chunk != 0) {
                word(0xF2800000u | (hw << 21) | (chunk << 5) | rd);  // movk
            }
        }
    }
};

} // namespace jit
} // namespace kiv

#endif // KIV_JIT_CODEGEN_H
