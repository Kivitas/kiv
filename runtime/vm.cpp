// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
#include "vm.h"

#include <kiv/opcodes.h>

#include <cstddef>
#include <string>

#include "bytecode.h"
#include "jit.h"

namespace kiv {

namespace {
constexpr size_t kInitialGcThreshold = 1u << 20;  // 1 MiB
constexpr size_t kMaxCallDepth = 1024;
constexpr size_t kCallSize = 1 + 2 * sizeof(uint32_t);
constexpr size_t kFunctionSize = 1 + sizeof(uint32_t);

// Each function sees only its own suffix of the shared operand and local stacks.
// The caller's values remain in those stacks as collector roots.
struct CallFrame {
    size_t return_ip = 0;
    size_t stack_base = 0;
    size_t locals_base = 0;
};
} // namespace

VM::VM(std::ostream& out, VmOptions opts)
    : heap_(kInitialGcThreshold, opts.gc_stress), out_(out) {
    heap_.set_roots(stack_, locals_);
    if (opts.jit) {
        if (!JitCache::supported()) {
            throw RuntimeError("JIT is not available in this build");
        }
        jit_ = std::make_unique<JitCache>();
    }
}

VM::~VM() = default;

void VM::run(const std::vector<uint8_t>& code) {
    const uint8_t* base = code.data();
    const size_t n = code.size();
    size_t ip = 0;
    CallFrame frame;
    std::vector<CallFrame> callers;

    stack_.clear();
    locals_.clear();
    if (jit_) {
        jit_->reset();  // the JIT cache is keyed by offset, so it is per chunk
    }

    auto need = [&](size_t bytes) {
        if (ip > n || bytes > n - ip) {
            throw RuntimeError("truncated bytecode at offset " + std::to_string(ip));
        }
    };

    while (true) {
        need(1);
        const uint8_t op = base[ip];
        if (jit_ && stack_.size() == frame.stack_base && op == KIV_OP_PUSH_INT) {
            // Try to run the whole expression starting here as native code. On
            // success the result is pushed and execution resumes at its PRINT.
            int64_t value = 0;
            size_t print_ip = 0;
            if (jit_->try_run(base, n, ip, value, print_ip)) {
                stack_.push_back(Value::Int(value));
                ip = print_ip;
                continue;
            }
        }

        switch (op) {
            case KIV_OP_PUSH_INT:
                need(9);
                stack_.push_back(Value::Int(read_i64(base + ip + 1)));
                ip += 9;
                break;

            case KIV_OP_PUSH_STR: {
                need(5);
                const uint32_t len = read_u32(base + ip + 1);
                if (len > n - ip - 5) {
                    throw RuntimeError("truncated string at bytecode offset " + std::to_string(ip));
                }
                std::string s(reinterpret_cast<const char*>(base + ip + 5), len);
                stack_.push_back(Value::Str(heap_.new_string(std::move(s))));
                ip += 5 + static_cast<size_t>(len);
                break;
            }

            case KIV_OP_ADD:
            case KIV_OP_SUB:
            case KIV_OP_MUL:
            case KIV_OP_EQ:
            case KIV_OP_NE:
            case KIV_OP_LT:
            case KIV_OP_LE:
            case KIV_OP_GT:
            case KIV_OP_GE:
                binary_op(op, frame.stack_base);
                ip += 1;
                break;

            case KIV_OP_NEG: {
                const Value v = pop(frame.stack_base);
                if (v.tag != Tag::Int) {
                    throw RuntimeError("type error: unary '-' requires an integer");
                }
                stack_.push_back(Value::Int(signed_bits(0 - static_cast<uint64_t>(v.i))));
                ++ip;
                break;
            }

            case KIV_OP_DECLARE_LOCAL:
                locals_.push_back(pop(frame.stack_base));
                ++ip;
                break;

            case KIV_OP_LOAD_LOCAL:
            case KIV_OP_STORE_LOCAL:
            case KIV_OP_TRUNCATE_LOCALS: {
                need(5);
                const uint32_t slot = read_u32(base + ip + 1);
                if (op == KIV_OP_LOAD_LOCAL) {
                    stack_.push_back(local(slot, frame.locals_base));
                } else if (op == KIV_OP_STORE_LOCAL) {
                    local(slot, frame.locals_base) = pop(frame.stack_base);
                } else {
                    if (slot > locals_.size() - frame.locals_base) {
                        throw RuntimeError("invalid local count " + std::to_string(slot));
                    }
                    locals_.resize(frame.locals_base + slot);
                }
                ip += 5;
                break;
            }

            case KIV_OP_JUMP:
            case KIV_OP_JUMP_IF_FALSE: {
                need(5);
                const uint32_t target = read_u32(base + ip + 1);
                if (target >= n) {
                    throw RuntimeError("jump target out of range");
                }
                ip += 5;
                if (op == KIV_OP_JUMP) {
                    ip = target;
                } else {
                    const Value condition = pop(frame.stack_base);
                    if (condition.tag != Tag::Int) {
                        throw RuntimeError("type error: condition requires an integer");
                    }
                    if (condition.i == 0) {
                        ip = target;
                    }
                }
                break;
            }

            case KIV_OP_CALL: {
                need(kCallSize);
                const size_t entry = read_u32(base + ip + 1);
                const size_t arity = read_u32(base + ip + 1 + sizeof(uint32_t));
                if (entry >= n || n - entry <= kFunctionSize || base[entry] != KIV_OP_FUNCTION) {
                    throw RuntimeError("invalid function entry");
                }
                if (arity != read_u32(base + entry + 1)) {
                    throw RuntimeError("function arity mismatch");
                }
                if (arity > stack_.size() - frame.stack_base) {
                    throw RuntimeError("stack underflow");
                }
                if (callers.size() == kMaxCallDepth) {
                    throw RuntimeError("maximum function call depth exceeded");
                }

                const size_t arguments = stack_.size() - arity;
                const size_t locals_base = locals_.size();
                callers.push_back(frame);
                const auto first_argument = stack_.end() - static_cast<std::ptrdiff_t>(arity);
                locals_.insert(locals_.end(), first_argument, stack_.end());
                stack_.resize(arguments);
                frame = {ip + kCallSize, arguments, locals_base};
                ip = entry + kFunctionSize;
                break;
            }

            case KIV_OP_RETURN:
                if (callers.empty()) {
                    throw RuntimeError("return outside a function");
                }
                if (stack_.size() - frame.stack_base != 1) {
                    throw RuntimeError("function must return exactly one value");
                }
                // The result is already above the preserved caller operands.
                locals_.resize(frame.locals_base);
                ip = frame.return_ip;
                frame = callers.back();
                callers.pop_back();
                break;

            case KIV_OP_FUNCTION:
                throw RuntimeError("function entry reached without a call");

            case KIV_OP_POP:
                pop(frame.stack_base);
                ++ip;
                break;

            case KIV_OP_PRINT: {
                const Value v = pop(frame.stack_base);
                if (v.tag == Tag::Int) {
                    out_ << v.i;
                } else {
                    out_ << v.as_string();
                }
                out_ << '\n';
                ip += 1;
                break;
            }

            case KIV_OP_HALT:
                if (!callers.empty()) {
                    throw RuntimeError("function halted without returning");
                }
                return;

            default:
                throw RuntimeError("unknown opcode " + std::to_string(op) + " at offset " +
                                   std::to_string(ip));
        }
    }
}

void VM::binary_op(uint8_t op, size_t stack_base) {
    if (stack_.size() - stack_base < 2) {
        throw RuntimeError("stack underflow");
    }
    const size_t top = stack_.size();
    // Operands stay on the stack until the result exists, so the collector can see them.
    const Value a = stack_[top - 2];
    const Value b = stack_[top - 1];

    Value result = Value::Int(0);
    if (op == KIV_OP_EQ || op == KIV_OP_NE) {
        const bool equal = a.tag == b.tag &&
                           (a.tag == Tag::Int ? a.i == b.i : a.as_string() == b.as_string());
        result = Value::Int(op == KIV_OP_EQ ? equal : !equal);
    } else if (a.tag == Tag::Int && b.tag == Tag::Int) {
        const uint64_t x = static_cast<uint64_t>(a.i);
        const uint64_t y = static_cast<uint64_t>(b.i);
        switch (op) {
            case KIV_OP_ADD: result = Value::Int(signed_bits(x + y)); break;
            case KIV_OP_SUB: result = Value::Int(signed_bits(x - y)); break;
            case KIV_OP_MUL: result = Value::Int(signed_bits(x * y)); break;
            case KIV_OP_LT: result = Value::Int(a.i < b.i); break;
            case KIV_OP_LE: result = Value::Int(a.i <= b.i); break;
            case KIV_OP_GT: result = Value::Int(a.i > b.i); break;
            case KIV_OP_GE: result = Value::Int(a.i >= b.i); break;
            default: throw RuntimeError("invalid binary opcode");
        }
    } else if (op == KIV_OP_ADD && a.tag == Tag::Str && b.tag == Tag::Str) {
        result = Value::Str(heap_.new_string(a.as_string() + b.as_string()));
    } else {
        throw RuntimeError("type error: operands do not support this operation");
    }

    stack_.resize(top - 2);
    stack_.push_back(result);
}

Value& VM::local(size_t slot, size_t locals_base) {
    if (slot >= locals_.size() - locals_base) {
        throw RuntimeError("invalid local slot " + std::to_string(slot));
    }
    return locals_[locals_base + slot];
}

Value VM::pop(size_t stack_base) {
    if (stack_.size() == stack_base) {
        throw RuntimeError("stack underflow");
    }
    const Value v = stack_.back();
    stack_.pop_back();
    return v;
}

} // namespace kiv
