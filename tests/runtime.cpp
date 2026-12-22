// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.

#include <cstdint>
#include <iostream>
#include <sstream>
#include <stdexcept>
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

void expect_runtime_error(kiv::VM& vm, const std::vector<uint8_t>& code) {
    try {
        vm.run(code);
    } catch (const kiv::RuntimeError&) {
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
    require(result == -5 && code[print_ip] == KIV_OP_PRINT, "incorrect native result");
    require(jit.compiled_regions() == 1, "missing compiled region");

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
        test_jit();
        std::cout << "runtime: all passed\n";
    } catch (const std::exception& error) {
        std::cerr << "runtime: " << error.what() << '\n';
        return 1;
    }
}
