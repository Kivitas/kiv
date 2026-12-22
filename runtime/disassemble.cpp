// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas

#include "disassemble.h"

#include <ostream>
#include <string>

#include <kiv/opcodes.h>

#include "bytecode.h"
#include "vm.h"

namespace kiv {

namespace {
enum class Operand { None, Integer, String, U32, Call };

struct Instruction {
    const char* name;
    Operand operand = Operand::None;
};

Instruction describe(KivOp op, size_t offset) {
    switch (op) {
        case KIV_OP_PUSH_INT: return {"PUSH_INT", Operand::Integer};
        case KIV_OP_PUSH_STR: return {"PUSH_STR", Operand::String};
        case KIV_OP_ADD: return {"ADD"};
        case KIV_OP_SUB: return {"SUB"};
        case KIV_OP_MUL: return {"MUL"};
        case KIV_OP_PRINT: return {"PRINT"};
        case KIV_OP_HALT: return {"HALT"};
        case KIV_OP_NEG: return {"NEG"};
        case KIV_OP_EQ: return {"EQ"};
        case KIV_OP_NE: return {"NE"};
        case KIV_OP_LT: return {"LT"};
        case KIV_OP_LE: return {"LE"};
        case KIV_OP_GT: return {"GT"};
        case KIV_OP_GE: return {"GE"};
        case KIV_OP_DECLARE_LOCAL: return {"DECLARE_LOCAL"};
        case KIV_OP_LOAD_LOCAL: return {"LOAD_LOCAL", Operand::U32};
        case KIV_OP_STORE_LOCAL: return {"STORE_LOCAL", Operand::U32};
        case KIV_OP_TRUNCATE_LOCALS: return {"TRUNCATE_LOCALS", Operand::U32};
        case KIV_OP_JUMP: return {"JUMP", Operand::U32};
        case KIV_OP_JUMP_IF_FALSE: return {"JUMP_IF_FALSE", Operand::U32};
        case KIV_OP_FUNCTION: return {"FUNCTION", Operand::U32};
        case KIV_OP_CALL: return {"CALL", Operand::Call};
        case KIV_OP_RETURN: return {"RETURN"};
        case KIV_OP_POP: return {"POP"};
    }
    throw RuntimeError("unknown opcode at bytecode offset " + std::to_string(offset));
}

void write_string(std::ostream& out, const uint8_t* data, size_t len) {
    constexpr char hex[] = "0123456789abcdef";
    out << '"';
    for (size_t i = 0; i < len; ++i) {
        const uint8_t c = data[i];
        if (c == '\\' || c == '"') {
            out << '\\' << static_cast<char>(c);
        } else if (c >= 0x20 && c <= 0x7e) {
            out << static_cast<char>(c);
        } else {
            out << "\\x" << hex[c >> 4] << hex[c & 0x0f];
        }
    }
    out << '"';
}
} // namespace

void disassemble(const std::vector<uint8_t>& code, std::ostream& out) {
    size_t ip = 0;
    while (ip < code.size()) {
        const size_t offset = ip;
        const Instruction inst = describe(static_cast<KivOp>(code[ip++]), offset);
        const auto require = [&](size_t len) {
            if (len > code.size() - ip) {
                throw RuntimeError("truncated instruction at bytecode offset " +
                                   std::to_string(offset));
            }
        };
        const auto read_word = [&]() {
            require(4);
            const uint32_t value = read_u32(code.data() + ip);
            ip += 4;
            return value;
        };

        out << offset << ' ' << inst.name;
        switch (inst.operand) {
            case Operand::None:
                break;
            case Operand::Integer:
                require(8);
                out << ' ' << read_i64(code.data() + ip);
                ip += 8;
                break;
            case Operand::String: {
                const uint32_t len = read_word();
                require(len);
                out << ' ';
                write_string(out, code.data() + ip, len);
                ip += len;
                break;
            }
            case Operand::U32:
                out << ' ' << read_word();
                break;
            case Operand::Call: {
                const uint32_t entry = read_word();
                const uint32_t arity = read_word();
                out << ' ' << entry << ' ' << arity;
                break;
            }
        }
        out << '\n';
    }
}

} // namespace kiv
