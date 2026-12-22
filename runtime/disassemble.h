// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas

#ifndef KIV_RUNTIME_DISASSEMBLE_H
#define KIV_RUNTIME_DISASSEMBLE_H

#include <cstdint>
#include <iosfwd>
#include <vector>

namespace kiv {

// List the byte offset, mnemonic, and operands of each instruction.
void disassemble(const std::vector<uint8_t>& code, std::ostream& out);

} // namespace kiv

#endif // KIV_RUNTIME_DISASSEMBLE_H
