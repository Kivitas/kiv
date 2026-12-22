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
    KIV_OP_PUSH_INT = 0x01, // i64 immediate (8 bytes)
    KIV_OP_PUSH_STR = 0x02, // u32 length (4 bytes), then that many UTF-8 bytes
    KIV_OP_ADD = 0x03,      // int+int, or str+str (concatenation)
    KIV_OP_SUB = 0x04,      // int-int
    KIV_OP_MUL = 0x05,      // int*int
    KIV_OP_PRINT = 0x06,    // pops one value and writes it plus a newline
    KIV_OP_HALT = 0x07,     // end of program
    KIV_OP_NEG = 0x08, // negate one integer
    KIV_OP_EQ = 0x09, // compare two values for equality
    KIV_OP_NE = 0x0A, // compare two values for inequality
    KIV_OP_LT = 0x0B, // integer less than
    KIV_OP_LE = 0x0C, // integer less than or equal
    KIV_OP_GT = 0x0D, // integer greater than
    KIV_OP_GE = 0x0E, // integer greater than or equal
    KIV_OP_DECLARE_LOCAL = 0x0F, // pop and append a local slot
    KIV_OP_LOAD_LOCAL = 0x10, // u32 slot index, push a copy
    KIV_OP_STORE_LOCAL = 0x11, // u32 slot index, pop and replace
    KIV_OP_TRUNCATE_LOCALS = 0x12, // u32 remaining local slots
    KIV_OP_JUMP = 0x13, // u32 absolute byte offset
    KIV_OP_JUMP_IF_FALSE = 0x14, // u32 absolute byte offset, pop integer condition
    KIV_OP_FUNCTION = 0x15, // u32 arity, entry marker for CALL
    KIV_OP_CALL = 0x16, // u32 entry offset, u32 arity
    KIV_OP_RETURN = 0x17, // return the sole operand of the active frame
    KIV_OP_POP = 0x18, // discard an operand
};

#endif // KIV_OPCODES_H
