// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.

#include <cstdint>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <vector>

#include <kiv/opcodes.h>

#include "jit.h"
#include "vm.h"

namespace {

void require(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void push(std::vector<uint8_t>& code, uint8_t small_integer) {
    code.push_back(KIV_OP_PUSH_INT);
    code.push_back(small_integer);
    code.insert(code.end(), 7, 0);
}

void write_u32(std::vector<uint8_t>& code, size_t offset, uint32_t value) {
    for (size_t byte = 0; byte < 4; ++byte) {
        code.at(offset + byte) = static_cast<uint8_t>(value >> (8 * byte));
    }
}

void append_u32(std::vector<uint8_t>& code, uint32_t value) {
    const size_t offset = code.size();
    code.resize(offset + 4);
    write_u32(code, offset, value);
}

void append_op(std::vector<uint8_t>& code, uint8_t op, uint32_t operand) {
    code.push_back(op);
    append_u32(code, operand);
}

void push_string(std::vector<uint8_t>& code, std::string_view value) {
    append_op(code, KIV_OP_PUSH_STR, static_cast<uint32_t>(value.size()));
    code.insert(code.end(), value.begin(), value.end());
}

void expect_runtime_error(kiv::VM& vm, const std::vector<uint8_t>& code,
                          std::string_view message = {}) {
    try {
        vm.run(code);
    } catch (const kiv::RuntimeError& error) {
        require(message.empty() || message == error.what(), "unexpected runtime error");
        return;
    }
    throw std::runtime_error("VM accepted invalid bytecode");
}

void test_vm() {
    std::ostringstream out;
    kiv::VM vm(out, {kiv::JitCache::supported(), true});
    expect_runtime_error(vm, {KIV_OP_JUMP, 20, 0, 0, 0});
    expect_runtime_error(vm, {KIV_OP_LOAD_LOCAL, 0, 0, 0, 0});
    expect_runtime_error(vm, {KIV_OP_STORE_LOCAL, 0, 0});
    expect_runtime_error(vm, {KIV_OP_PUSH_STR, 0xFF, 0xFF, 0xFF, 0xFF});

    std::vector<uint8_t> declaring;
    push(declaring, 7);
    declaring.insert(declaring.end(), {KIV_OP_DECLARE_LOCAL, KIV_OP_HALT});
    vm.run(declaring);
    expect_runtime_error(vm, {KIV_OP_LOAD_LOCAL, 0, 0, 0, 0});

    std::vector<uint8_t> first;
    std::vector<uint8_t> second;
    push(first, 4);
    push(second, 2);
    first.insert(first.end(), {KIV_OP_PRINT, KIV_OP_HALT});
    second.insert(second.end(), {KIV_OP_PRINT, KIV_OP_HALT});
    vm.run(first);
    vm.run(second);
    require(out.str() == "4\n2\n", "VM reused results across bytecode chunks");
}

void test_call_frames(bool use_jit) {
    std::ostringstream out;
    kiv::VM vm(out, {use_jit, true});

    std::vector<uint8_t> code;
    push_string(code, "caller local");
    code.push_back(KIV_OP_DECLARE_LOCAL);
    push_string(code, "left + ");
    push_string(code, "first");
    push_string(code, " second");
    const size_t target = code.size() + 1;
    append_op(code, KIV_OP_CALL, 0);
    append_u32(code, 2);
    code.insert(code.end(), {KIV_OP_ADD, KIV_OP_PRINT});
    append_op(code, KIV_OP_LOAD_LOCAL, 0);
    code.insert(code.end(), {KIV_OP_PRINT, KIV_OP_HALT});

    write_u32(code, target, static_cast<uint32_t>(code.size()));
    append_op(code, KIV_OP_FUNCTION, 2);
    push(code, 1);
    code.push_back(KIV_OP_PRINT);
    append_op(code, KIV_OP_LOAD_LOCAL, 0);
    append_op(code, KIV_OP_LOAD_LOCAL, 1);
    code.push_back(KIV_OP_ADD);
    push_string(code, "!");
    code.push_back(KIV_OP_ADD);
    append_op(code, KIV_OP_STORE_LOCAL, 0);
    append_op(code, KIV_OP_TRUNCATE_LOCALS, 1);
    append_op(code, KIV_OP_LOAD_LOCAL, 0);
    code.push_back(KIV_OP_RETURN);

    vm.run(code);
    require(out.str() == "1\nleft + first second!\ncaller local\n",
            "function call lost an operand, local or GC root");
}

void test_call_errors() {
    std::ostringstream out;
    kiv::VM vm(out, {});

    // A callee cannot consume a suspended caller operand or address a caller local.
    std::vector<uint8_t> code;
    push(code, 3);
    code.push_back(KIV_OP_DECLARE_LOCAL);
    push(code, 7);
    const size_t target = code.size() + 1;
    append_op(code, KIV_OP_CALL, 0);
    append_u32(code, 0);
    code.push_back(KIV_OP_HALT);
    const size_t entry = code.size();
    write_u32(code, target, static_cast<uint32_t>(entry));
    append_op(code, KIV_OP_FUNCTION, 0);
    const size_t body = code.size();
    code.insert(code.end(), {KIV_OP_POP, KIV_OP_RETURN});
    expect_runtime_error(vm, code);

    code.resize(body);
    append_op(code, KIV_OP_LOAD_LOCAL, 0);
    code.push_back(KIV_OP_RETURN);
    expect_runtime_error(vm, code);

    write_u32(code, entry + 1, 1);
    expect_runtime_error(vm, code);
    expect_runtime_error(vm, {KIV_OP_RETURN});
    vm.run({KIV_OP_HALT});
}

std::vector<uint8_t> chain_calls(size_t count) {
    std::vector<uint8_t> code;
    size_t target = code.size() + 1;
    append_op(code, KIV_OP_CALL, 0);
    append_u32(code, 0);
    code.insert(code.end(), {KIV_OP_POP, KIV_OP_HALT});

    for (size_t i = 1; i <= count; ++i) {
        write_u32(code, target, static_cast<uint32_t>(code.size()));
        append_op(code, KIV_OP_FUNCTION, 0);
        if (i == count) {
            push(code, 1);
        } else {
            target = code.size() + 1;
            append_op(code, KIV_OP_CALL, 0);
            append_u32(code, 0);
        }
        code.push_back(KIV_OP_RETURN);
    }
    return code;
}

void test_call_depth() {
    std::ostringstream out;
    kiv::VM vm(out, {});
    vm.run(chain_calls(1024));
    expect_runtime_error(vm, chain_calls(1025), "maximum function call depth exceeded");
}

void test_jit() {
    if (!kiv::JitCache::supported()) {
        return;
    }

    kiv::JitCache jit;
    int64_t result = 0;
    size_t print_ip = 0;
    std::vector<uint8_t> code;
    push(code, 7);
    push(code, 2);
    code.insert(code.end(), {KIV_OP_SUB, KIV_OP_NEG, KIV_OP_PRINT, KIV_OP_HALT});
    require(jit.try_run(code.data(), code.size(), 0, result, print_ip),
            "JIT did not compile an integer expression");
    require(result == -5 && print_ip < code.size() && code[print_ip] == KIV_OP_PRINT,
            "incorrect native result");
    require(jit.compiled_regions() == 1, "missing compiled region");

    jit.reset();
    code.clear();
    push(code, 0);
    push(code, 5);
    code.push_back(KIV_OP_SUB);
    push(code, 0);
    code.insert(code.end(), {KIV_OP_LT, KIV_OP_PRINT, KIV_OP_HALT});
    require(jit.try_run(code.data(), code.size(), 0, result, print_ip) && result == 1 &&
                print_ip < code.size() && code[print_ip] == KIV_OP_PRINT,
            "JIT did not preserve signed comparison");

    jit.reset();
    code.clear();
    for (size_t i = 0; i < 256; ++i) {
        push(code, 1);
    }
    code.insert(code.end(), 255, KIV_OP_ADD);
    code.insert(code.end(), {KIV_OP_PRINT, KIV_OP_HALT});
    require(!jit.try_run(code.data(), code.size(), 0, result, print_ip),
            "JIT exceeded its native stack budget");
}
} // namespace

int main() {
    try {
        test_vm();
        test_call_frames(false);
        if (kiv::JitCache::supported()) {
            test_call_frames(true);
        }
        test_call_errors();
        test_call_depth();
        test_jit();
        std::cout << "runtime: all passed\n";
    } catch (const std::exception& error) {
        std::cerr << "runtime: " << error.what() << '\n';
        return 1;
    }
}
