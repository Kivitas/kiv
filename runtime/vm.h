// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
#ifndef KIV_RUNTIME_VM_H
#define KIV_RUNTIME_VM_H

#include <cstdint>
#include <memory>
#include <ostream>
#include <stdexcept>
#include <vector>

#include "heap.h"
#include "value.h"

namespace kiv {

class JitCache;

struct VmOptions {
    bool jit = false;               // compile hot integer-only regions to native code
    bool gc_stress = false;         // collect before every allocation
    uint32_t jit_threshold = 16;    // executions of a region's start before it is compiled
};

class RuntimeError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// Stack-based bytecode interpreter with call frames. Optionally runs hot
// integer-only regions as native code (see jit/jit.h).
class VM {
public:
    VM(std::ostream& out, VmOptions opts);
    ~VM();

    VM(const VM&) = delete;
    VM& operator=(const VM&) = delete;

    // Runs one bytecode chunk. Throws RuntimeError on type errors, bounds errors and malformed bytecode.
    void run(const std::vector<uint8_t>& code);

    const Heap& heap() const { return heap_; }
    size_t jit_regions() const;

private:
    struct Frame {
        size_t return_ip;
        size_t saved_bp;
        size_t saved_nlocals;
    };

    static constexpr size_t kMaxFrames = 100000;

    void binary_op(uint8_t op);
    void unary_op(uint8_t op);
    void print_value(const Value& v);
    Value pop();

    Heap heap_;
    std::vector<Value> stack_;   // locals and operands of every active frame
    std::vector<Frame> frames_;  // active calls, not counting the top level
    size_t bp_ = 0;              // index of the current frame's first local
    size_t nlocals_ = 0;         // locals in the current frame
    std::ostream& out_;
    VmOptions opts_;
    std::unique_ptr<JitCache> jit_;
};

} // namespace kiv

#endif // KIV_RUNTIME_VM_H
