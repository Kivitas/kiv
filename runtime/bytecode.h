// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
#ifndef KIV_RUNTIME_BYTECODE_H
#define KIV_RUNTIME_BYTECODE_H

#include <cstddef>
#include <cstdint>
#include <limits>

namespace kiv {

// Interpret unsigned bits as a signed two's-complement integer in C++17.
inline int64_t signed_bits(uint64_t bits) {
    if (bits <= static_cast<uint64_t>(std::numeric_limits<int64_t>::max())) {
        return static_cast<int64_t>(bits);
    }
    return -1 - static_cast<int64_t>(~bits);
}

// Bytecode immediates are little-endian; decode byte-by-byte so the
// runtime is correct on any host byte order.
inline int64_t read_i64(const uint8_t* p) {
    uint64_t v = 0;
    for (int k = 7; k >= 0; --k) {
        v = (v << 8) | p[k];
    }
    return signed_bits(v);
}

inline uint32_t read_u32(const uint8_t* p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

} // namespace kiv

#endif // KIV_RUNTIME_BYTECODE_H
