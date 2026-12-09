// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
//
// Region translation: bytecode in, machine code out, through any Emitter.
// Kept separate from the executable-memory code in jit.cpp so that tests can
// translate with either backend and inspect or run the result.
#ifndef KIV_JIT_TRANSLATE_H
#define KIV_JIT_TRANSLATE_H

#include <kiv/opcodes.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

#include "bytecode.h"
#include "codegen.h"

namespace kiv {
namespace jit {

// Longest region the compiler will emit, in bytecode instructions.
constexpr size_t kMaxRegionOps = 4096;

inline bool is_unary(uint8_t op) { return op == KIV_OP_NEG || op == KIV_OP_NOT; }

inline bool is_binary(uint8_t op) {
    return (op >= KIV_OP_ADD && op <= KIV_OP_MUL) || (op >= KIV_OP_EQ && op <= KIV_OP_GE);
}

inline bool supported_op(uint8_t op) {
    return op == KIV_OP_PUSH_INT || op == KIV_OP_LOAD_LOCAL || op == KIV_OP_STORE_LOCAL ||
           op == KIV_OP_POP || op == KIV_OP_PRINT || op == KIV_OP_JUMP ||
           op == KIV_OP_JUMP_IF_FALSE || is_unary(op) || is_binary(op);
}

// Translates the region starting at `start` into `em`. Returns false if the
// region cannot be compiled; `em` is then discarded.
inline bool translate(Emitter& em, const uint8_t* code, size_t len, size_t start,
                      std::vector<uint32_t>& slots, uintptr_t helper) {
    if (start >= len || !supported_op(code[start])) {
        return false;  // a region must make progress before it can exit
    }

    struct PendingJump {
        Fixup fix;
        size_t target;  // bytecode offset
    };
    std::vector<PendingJump> jumps;
    std::unordered_map<size_t, size_t> code_at;  // bytecode offset -> code offset

    em.prologue();
    size_t depth = 0;  // values on the native stack
    size_t ip = start;

    for (size_t ops = 0;; ++ops) {
        if (ip >= len || ops >= kMaxRegionOps || !supported_op(code[ip])) {
            // Leave for the interpreter. The value stack must be empty here.
            if (depth != 0) {
                return false;
            }
            em.exit_with(ip);
            break;
        }

        code_at.emplace(ip, em.here());
        const uint8_t op = code[ip];
        switch (op) {
            case KIV_OP_PUSH_INT:
                if (ip + 9 > len) {
                    return false;
                }
                em.push_int(read_i64(code + ip + 1));
                ++depth;
                ip += 9;
                break;

            case KIV_OP_LOAD_LOCAL:
            case KIV_OP_STORE_LOCAL: {
                if (ip + 5 > len) {
                    return false;
                }
                const uint32_t slot = read_u32(code + ip + 1);
                if (!em.can_address_local(slot)) {
                    return false;
                }
                slots.push_back(slot);
                if (op == KIV_OP_LOAD_LOCAL) {
                    em.load_local(slot);
                    ++depth;
                } else {
                    if (depth < 1) {
                        return false;
                    }
                    em.store_local(slot);
                    --depth;
                }
                ip += 5;
                break;
            }

            case KIV_OP_POP:
                if (depth < 1) {
                    return false;
                }
                em.drop();
                --depth;
                ip += 1;
                break;

            case KIV_OP_PRINT:
                if (depth < 1) {
                    return false;
                }
                em.print_int(depth - 1, helper);
                --depth;
                ip += 1;
                break;

            case KIV_OP_JUMP:
                // Jumps only occur between statements, where nothing is pending.
                if (ip + 5 > len || depth != 0) {
                    return false;
                }
                jumps.push_back(PendingJump{em.jump(), read_u32(code + ip + 1)});
                ip += 5;
                break;

            case KIV_OP_JUMP_IF_FALSE:
                // The condition is the only value pending, and it is consumed here.
                if (ip + 5 > len || depth != 1) {
                    return false;
                }
                jumps.push_back(PendingJump{em.jump_if_zero(), read_u32(code + ip + 1)});
                depth = 0;
                ip += 5;
                break;

            default:
                if (is_unary(op)) {
                    if (depth < 1) {
                        return false;
                    }
                    em.unary(op);
                } else {
                    if (depth < 2) {
                        return false;
                    }
                    em.binary(op);
                    --depth;
                }
                ip += 1;
                break;
        }
    }

    // Resolve jumps. A target inside the region jumps to its code. Any other
    // target gets an exit stub that returns that offset to the interpreter.
    std::unordered_map<size_t, size_t> stubs;
    for (const PendingJump& j : jumps) {
        const auto inside = code_at.find(j.target);
        if (inside != code_at.end()) {
            em.patch(j.fix, inside->second);
            continue;
        }
        auto stub = stubs.find(j.target);
        if (stub == stubs.end()) {
            stub = stubs.emplace(j.target, em.here()).first;
            em.exit_with(j.target);
        }
        em.patch(j.fix, stub->second);
    }

    std::sort(slots.begin(), slots.end());
    slots.erase(std::unique(slots.begin(), slots.end()), slots.end());
    return true;
}

} // namespace jit
} // namespace kiv

#endif // KIV_JIT_TRANSLATE_H
