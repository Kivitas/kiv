// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
//
// Bytecode format shared by the Rust frontend and the C++ runtime.
// Keep this in sync with frontend/src/opcodes.rs (a unit test checks it).
#ifndef KIV_OPCODES_H
#define KIV_OPCODES_H

#include <cstdint>

// Immediates are little-endian regardless of host byte order.
enum KivOp : uint8_t {
    // Operands follow the opcode. Immediates and u32 operands are little-endian.
    KIV_OP_PUSH_INT = 0x01,      // i64 (8 bytes): push an integer
    KIV_OP_PUSH_STR = 0x02,      // u32 length, then that many UTF-8 bytes: push a string
    KIV_OP_ADD = 0x03,           // pop b, pop a, push a+b (int+int, or str+str concatenation)
    KIV_OP_SUB = 0x04,           // pop b, pop a, push a-b (ints)
    KIV_OP_MUL = 0x05,           // pop b, pop a, push a*b (ints)
    KIV_OP_PRINT = 0x06,         // pop a value and print it, then a newline
    KIV_OP_HALT = 0x07,          // end of the top-level program
    KIV_OP_NEG = 0x08,           // pop a, push -a (int)
    KIV_OP_NOT = 0x09,           // pop a, push 1 if a is 0, else 0 (int)
    KIV_OP_EQ = 0x0A,            // pop b, pop a, push a==b (any types; different types are unequal)
    KIV_OP_NE = 0x0B,            // pop b, pop a, push a!=b
    KIV_OP_LT = 0x0C,            // pop b, pop a, push a<b (ints or strings)
    KIV_OP_LE = 0x0D,            // pop b, pop a, push a<=b
    KIV_OP_GT = 0x0E,            // pop b, pop a, push a>b
    KIV_OP_GE = 0x0F,            // pop b, pop a, push a>=b
    KIV_OP_POP = 0x10,           // discard the top value
    KIV_OP_LOAD_LOCAL = 0x11,    // u32 slot: push the local in that slot
    KIV_OP_STORE_LOCAL = 0x12,   // u32 slot: pop a value into that slot
    KIV_OP_JUMP = 0x13,          // u32 target: continue at the byte offset target
    KIV_OP_JUMP_IF_FALSE = 0x14, // u32 target: pop an int; jump if it is 0
    KIV_OP_CALL = 0x15,          // u32 entry, u8 argc: call with the top argc values as arguments
    KIV_OP_ENTER = 0x16,         // u32 nlocals: start a frame; sized for the parameters and locals
    KIV_OP_RETURN = 0x17,        // pop the return value, drop the frame, push the value for the caller
    KIV_OP_MAKE_LIST = 0x18,     // u32 n: pop n values (first pushed first), push a new list
    KIV_OP_INDEX = 0x19,         // pop index, pop list, push list[index]
    KIV_OP_STORE_INDEX = 0x1A,   // pop value, pop index, pop list: list[index] = value
    KIV_OP_LEN = 0x1B,           // pop a list or string, push its length
    KIV_OP_REPEAT = 0x1C,        // pop count, pop value, push a list of count copies of value
};

#endif // KIV_OPCODES_H
