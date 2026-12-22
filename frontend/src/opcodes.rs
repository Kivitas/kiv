// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.

//! Opcode values. Must match include/kiv/opcodes.h; the test below checks that.

pub const OP_PUSH_INT: u8 = 0x01;
pub const OP_PUSH_STR: u8 = 0x02;
pub const OP_ADD: u8 = 0x03;
pub const OP_SUB: u8 = 0x04;
pub const OP_MUL: u8 = 0x05;
pub const OP_PRINT: u8 = 0x06;
pub const OP_HALT: u8 = 0x07;
pub const OP_NEG: u8 = 0x08;
pub const OP_EQ: u8 = 0x09;
pub const OP_NE: u8 = 0x0A;
pub const OP_LT: u8 = 0x0B;
pub const OP_LE: u8 = 0x0C;
pub const OP_GT: u8 = 0x0D;
pub const OP_GE: u8 = 0x0E;
pub const OP_DECLARE_LOCAL: u8 = 0x0F;
pub const OP_LOAD_LOCAL: u8 = 0x10;
pub const OP_STORE_LOCAL: u8 = 0x11;
pub const OP_TRUNCATE_LOCALS: u8 = 0x12;
pub const OP_JUMP: u8 = 0x13;
pub const OP_JUMP_IF_FALSE: u8 = 0x14;
pub const OP_FUNCTION: u8 = 0x15;
pub const OP_CALL: u8 = 0x16;
pub const OP_RETURN: u8 = 0x17;
pub const OP_POP: u8 = 0x18;

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn values_match_c_header() {
        let header = include_str!("../../include/kiv/opcodes.h");
        let pairs = [
            ("PUSH_INT", OP_PUSH_INT),
            ("PUSH_STR", OP_PUSH_STR),
            ("ADD", OP_ADD),
            ("SUB", OP_SUB),
            ("MUL", OP_MUL),
            ("PRINT", OP_PRINT),
            ("HALT", OP_HALT),
            ("NEG", OP_NEG),
            ("EQ", OP_EQ),
            ("NE", OP_NE),
            ("LT", OP_LT),
            ("LE", OP_LE),
            ("GT", OP_GT),
            ("GE", OP_GE),
            ("DECLARE_LOCAL", OP_DECLARE_LOCAL),
            ("LOAD_LOCAL", OP_LOAD_LOCAL),
            ("STORE_LOCAL", OP_STORE_LOCAL),
            ("TRUNCATE_LOCALS", OP_TRUNCATE_LOCALS),
            ("JUMP", OP_JUMP),
            ("JUMP_IF_FALSE", OP_JUMP_IF_FALSE),
            ("FUNCTION", OP_FUNCTION),
            ("CALL", OP_CALL),
            ("RETURN", OP_RETURN),
            ("POP", OP_POP),
        ];
        for (name, value) in pairs {
            let needle = format!("KIV_OP_{name} = 0x{value:02X}");
            assert!(header.contains(&needle), "{needle} not found in opcodes.h");
        }
    }
}
