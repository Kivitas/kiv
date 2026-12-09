// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.
#include "vm.h"

#include <kiv/opcodes.h>

#include <algorithm>
#include <sstream>
#include <string>

#include "bytecode.h"
#include "jit.h"

namespace kiv {

namespace {

constexpr size_t kInitialGcThreshold = 1u << 20;  // 1 MiB
constexpr int64_t kMaxRepeat = int64_t{1} << 28;  // bounds the memory one repeat() may take
constexpr size_t kMaxPrintDepth = 10000;          // bounds the C++ recursion when printing lists

bool values_equal(const Value& a, const Value& b) {
    if (a.tag != b.tag) {
        return false;
    }
    switch (a.tag) {
        case Tag::Int:
            return a.i == b.i;
        case Tag::Str:
            return a.as_string() == b.as_string();
        case Tag::List:
            return a.obj == b.obj;  // lists compare by identity
    }
    return false;
}

// Ordering test for an opcode, given the three-way comparison result c.
bool ordering_holds(uint8_t op, int c) {
    switch (op) {
        case KIV_OP_LT:
            return c < 0;
        case KIV_OP_LE:
            return c <= 0;
        case KIV_OP_GT:
            return c > 0;
        default:
            return c >= 0;  // KIV_OP_GE
    }
}

void format_value(std::ostream& out, const Value& v, bool quote, std::vector<const ListObject*>& open) {
    switch (v.tag) {
        case Tag::Int:
            out << v.i;
            return;
        case Tag::Str:
            if (quote) {
                out << '"' << v.as_string() << '"';
            } else {
                out << v.as_string();
            }
            return;
        case Tag::List: {
            const ListObject* list = v.as_list();
            if (std::find(open.begin(), open.end(), list) != open.end()) {
                out << "[...]";  // a list that contains itself
                return;
            }
            if (open.size() >= kMaxPrintDepth) {
                throw RuntimeError("list is nested too deeply to print");
            }
            open.push_back(list);
            out << '[';
            bool first = true;
            for (const Value& item : list->items) {
                if (!first) {
                    out << ", ";
                }
                first = false;
                format_value(out, item, true, open);
            }
            out << ']';
            open.pop_back();
            return;
        }
    }
}

} // namespace

VM::VM(std::ostream& out, VmOptions opts)
    : heap_(kInitialGcThreshold, opts.gc_stress), out_(out), opts_(opts) {
    heap_.set_roots(&stack_);
    if (opts.jit) {
        if (!JitCache::supported()) {
            throw RuntimeError("JIT is not available in this build");
        }
        jit_ = std::make_unique<JitCache>(opts.jit_threshold);
    }
}

VM::~VM() = default;

size_t VM::jit_regions() const {
    return jit_ ? jit_->compiled_regions() : 0;
}

void VM::run(const std::vector<uint8_t>& code) {
    const uint8_t* base = code.data();
    const size_t n = code.size();
    size_t ip = 0;

    stack_.clear();
    frames_.clear();
    bp_ = 0;
    nlocals_ = 0;
    if (jit_) {
        jit_->reset(n);  // compiled regions are keyed by offset, so they are per chunk
    }

    auto need = [&](size_t bytes) {
        if (ip + bytes > n) {
            throw RuntimeError("truncated bytecode at offset " + std::to_string(ip));
        }
    };
    auto target_of = [&](size_t operand_ip) -> size_t {
        const size_t target = read_u32(base + operand_ip);
        if (target > n) {
            throw RuntimeError("jump target out of range at offset " + std::to_string(operand_ip));
        }
        return target;
    };
    auto local_slot = [&](size_t operand_ip) -> size_t {
        const size_t slot = read_u32(base + operand_ip);
        if (slot >= nlocals_) {
            throw RuntimeError("local slot " + std::to_string(slot) + " out of range");
        }
        return bp_ + slot;
    };

    while (true) {
        // A statement boundary (empty operand stack) may start a native region.
        if (jit_ && stack_.size() == bp_ + nlocals_ && jit_->may_run(ip)) {
            size_t resume = 0;
            if (jit_->try_run(base, n, ip, stack_.data() + bp_, nlocals_, out_, resume)) {
                ip = resume;
                continue;
            }
        }

        need(1);
        const uint8_t op = base[ip];
        switch (op) {
            case KIV_OP_PUSH_INT:
                need(9);
                stack_.push_back(Value::Int(read_i64(base + ip + 1)));
                ip += 9;
                break;

            case KIV_OP_PUSH_STR: {
                need(5);
                const uint32_t len = read_u32(base + ip + 1);
                need(5 + static_cast<size_t>(len));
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
                binary_op(op);
                ip += 1;
                break;

            case KIV_OP_NEG:
            case KIV_OP_NOT:
                unary_op(op);
                ip += 1;
                break;

            case KIV_OP_POP:
                pop();
                ip += 1;
                break;

            case KIV_OP_PRINT: {
                const Value v = pop();
                // Format first, so a value that fails part-way (too deeply nested)
                // leaves no partial line behind.
                std::ostringstream line;
                std::vector<const ListObject*> open;
                format_value(line, v, false, open);
                out_ << line.str() << '\n';
                ip += 1;
                break;
            }

            case KIV_OP_HALT:
                return;

            case KIV_OP_LOAD_LOCAL: {
                need(5);
                const size_t at = local_slot(ip + 1);
                stack_.push_back(stack_[at]);
                ip += 5;
                break;
            }

            case KIV_OP_STORE_LOCAL: {
                need(5);
                const size_t at = local_slot(ip + 1);
                stack_[at] = pop();
                ip += 5;
                break;
            }

            case KIV_OP_JUMP:
                need(5);
                ip = target_of(ip + 1);
                break;

            case KIV_OP_JUMP_IF_FALSE: {
                need(5);
                const size_t target = target_of(ip + 1);
                const Value c = pop();
                if (c.tag != Tag::Int) {
                    throw RuntimeError("type error: a condition must be an integer");
                }
                ip = c.i == 0 ? target : ip + 5;
                break;
            }

            case KIV_OP_CALL: {
                need(6);
                const size_t target = target_of(ip + 1);
                const size_t argc = base[ip + 5];
                if (stack_.size() - (bp_ + nlocals_) < argc) {
                    throw RuntimeError("stack underflow");
                }
                if (frames_.size() >= kMaxFrames) {
                    throw RuntimeError("stack overflow: too many nested calls");
                }
                frames_.push_back(Frame{ip + 6, bp_, nlocals_});
                bp_ = stack_.size() - argc;  // the arguments become the first locals
                nlocals_ = 0;                // set by the callee's ENTER
                ip = target;
                break;
            }

            case KIV_OP_ENTER: {
                need(5);
                const size_t nl = read_u32(base + ip + 1);
                nlocals_ = nl;
                stack_.resize(bp_ + nl, Value::Int(0));
                ip += 5;
                break;
            }

            case KIV_OP_RETURN: {
                const Value v = pop();
                if (frames_.empty()) {
                    throw RuntimeError("'return' outside of a function");
                }
                const Frame f = frames_.back();
                frames_.pop_back();
                stack_.resize(bp_);  // drop the callee's locals and operands
                stack_.push_back(v);
                bp_ = f.saved_bp;
                nlocals_ = f.saved_nlocals;
                ip = f.return_ip;
                break;
            }

            case KIV_OP_MAKE_LIST: {
                need(5);
                const size_t count = read_u32(base + ip + 1);
                if (stack_.size() < count) {
                    throw RuntimeError("stack underflow");
                }
                const size_t first = stack_.size() - count;
                // The items stay on the stack while the list is allocated, so they are roots.
                ListObject* list = heap_.new_list(stack_.data() + first, count);
                stack_.resize(first);
                stack_.push_back(Value::List(list));
                ip += 5;
                break;
            }

            case KIV_OP_INDEX: {
                const Value index = pop();
                const Value target = pop();
                if (target.tag != Tag::List) {
                    throw RuntimeError("type error: only lists can be indexed");
                }
                if (index.tag != Tag::Int) {
                    throw RuntimeError("type error: an index must be an integer");
                }
                const auto& items = target.as_list()->items;
                if (index.i < 0 || static_cast<uint64_t>(index.i) >= items.size()) {
                    throw RuntimeError("index " + std::to_string(index.i) +
                                       " out of range for list of length " +
                                       std::to_string(items.size()));
                }
                stack_.push_back(items[static_cast<size_t>(index.i)]);
                ip += 1;
                break;
            }

            case KIV_OP_STORE_INDEX: {
                const Value value = pop();
                const Value index = pop();
                const Value target = pop();
                if (target.tag != Tag::List) {
                    throw RuntimeError("type error: only lists can be indexed");
                }
                if (index.tag != Tag::Int) {
                    throw RuntimeError("type error: an index must be an integer");
                }
                auto& items = target.as_list_mut()->items;
                if (index.i < 0 || static_cast<uint64_t>(index.i) >= items.size()) {
                    throw RuntimeError("index " + std::to_string(index.i) +
                                       " out of range for list of length " +
                                       std::to_string(items.size()));
                }
                items[static_cast<size_t>(index.i)] = value;
                ip += 1;
                break;
            }

            case KIV_OP_REPEAT: {
                // Both operands stay on the stack during the allocation, so they remain roots.
                if (stack_.size() < 2) {
                    throw RuntimeError("stack underflow");
                }
                const Value fill = stack_[stack_.size() - 2];
                const Value count = stack_.back();
                if (count.tag != Tag::Int) {
                    throw RuntimeError("type error: repeat count must be an integer");
                }
                if (count.i < 0 || count.i > kMaxRepeat) {
                    throw RuntimeError("repeat count " + std::to_string(count.i) + " is out of range");
                }
                ListObject* list = heap_.new_repeated(fill, static_cast<size_t>(count.i));
                stack_.resize(stack_.size() - 2);
                stack_.push_back(Value::List(list));
                ip += 1;
                break;
            }

            case KIV_OP_LEN: {
                const Value v = pop();
                if (v.tag == Tag::List) {
                    stack_.push_back(Value::Int(static_cast<int64_t>(v.as_list()->items.size())));
                } else if (v.tag == Tag::Str) {
                    stack_.push_back(Value::Int(static_cast<int64_t>(v.as_string().size())));
                } else {
                    throw RuntimeError("type error: len needs a list or a string");
                }
                ip += 1;
                break;
            }

            default:
                throw RuntimeError("unknown opcode " + std::to_string(op) + " at offset " +
                                   std::to_string(ip));
        }
    }
}

void VM::binary_op(uint8_t op) {
    if (stack_.size() < 2) {
        throw RuntimeError("stack underflow");
    }
    const size_t top = stack_.size();
    // Operands stay on the stack until the result exists, so the collector can see them.
    const Value a = stack_[top - 2];
    const Value b = stack_[top - 1];

    Value result = Value::Int(0);
    if (op == KIV_OP_EQ || op == KIV_OP_NE) {
        const bool eq = values_equal(a, b);
        result = Value::Int(op == KIV_OP_EQ ? eq : !eq);
    } else if (a.tag == Tag::Int && b.tag == Tag::Int) {
        // Unsigned arithmetic wraps well-defined, matching the JIT's machine instructions.
        const uint64_t x = static_cast<uint64_t>(a.i);
        const uint64_t y = static_cast<uint64_t>(b.i);
        switch (op) {
            case KIV_OP_ADD:
                result = Value::Int(static_cast<int64_t>(x + y));
                break;
            case KIV_OP_SUB:
                result = Value::Int(static_cast<int64_t>(x - y));
                break;
            case KIV_OP_MUL:
                result = Value::Int(static_cast<int64_t>(x * y));
                break;
            default:
                result = Value::Int(ordering_holds(op, a.i < b.i ? -1 : (a.i > b.i ? 1 : 0)));
                break;
        }
    } else if (op == KIV_OP_ADD && a.tag == Tag::Str && b.tag == Tag::Str) {
        result = Value::Str(heap_.new_string(a.as_string() + b.as_string()));
    } else if (op >= KIV_OP_LT && op <= KIV_OP_GE && a.tag == Tag::Str && b.tag == Tag::Str) {
        const int c = a.as_string().compare(b.as_string());
        result = Value::Int(ordering_holds(op, c < 0 ? -1 : (c > 0 ? 1 : 0)));
    } else {
        throw RuntimeError("type error: operands do not support this operation");
    }

    stack_.resize(top - 2);
    stack_.push_back(result);
}

void VM::unary_op(uint8_t op) {
    if (stack_.empty()) {
        throw RuntimeError("stack underflow");
    }
    Value& v = stack_.back();
    if (v.tag != Tag::Int) {
        throw RuntimeError("type error: operand must be an integer");
    }
    if (op == KIV_OP_NEG) {
        v.i = static_cast<int64_t>(0u - static_cast<uint64_t>(v.i));
    } else {
        v.i = v.i == 0 ? 1 : 0;
    }
}

Value VM::pop() {
    if (stack_.empty()) {
        throw RuntimeError("stack underflow");
    }
    const Value v = stack_.back();
    stack_.pop_back();
    return v;
}

} // namespace kiv
