// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.

#include <cstdint>
#include <exception>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <kiv/frontend.h>

#include "jit.h"
#include "vm.h"

namespace {

constexpr int kExitCompileError = 1;
constexpr int kExitRuntimeError = 2;
constexpr int kExitUsage = 64;
constexpr int kExitNoInput = 66;

struct FrontendResult {
    KivBytes code{};
    KivBytes error{};

    ~FrontendResult() {
        kiv_bytes_free(&code);
        kiv_bytes_free(&error);
    }
};

void usage(std::ostream& os) {
    os << "usage: kiv [options] [--] <script.kiv | ->\n"
          "  -             read the script from stdin\n"
          "  --check       compile without running the script\n"
          "  --jit         compile integer expressions to x86-64 machine code\n"
          "  --gc-stress   run the garbage collector before every allocation\n"
          "  --gc-stats    print collector statistics to stderr\n"
          "  -h, --help    show this help\n";
}

bool read_source(std::istream& in, std::string& source) {
    char buffer[8192];
    do {
        in.read(buffer, sizeof(buffer));
        source.append(buffer, static_cast<size_t>(in.gcount()));
    } while (in);
    return in.eof() && !in.bad();
}

bool read_path(const std::string& path, std::string& source) {
    if (path == "-") {
        return read_source(std::cin, source);
    }
    std::ifstream file(path, std::ios::binary);
    return file && read_source(file, source);
}

int run(const std::string& path, kiv::VmOptions opts, bool check_only, bool show_stats) {
    std::string source;
    if (!read_path(path, source)) {
        std::cerr << "kiv: cannot read " << path << "\n";
        return kExitNoInput;
    }

    FrontendResult compiled;
    const auto* bytes = reinterpret_cast<const uint8_t*>(source.data());
    if (kiv_compile(bytes, source.size(), &compiled.code, &compiled.error) != 0) {
        std::cerr << path << ":";
        if (compiled.error.len != 0) {
            std::cerr << std::string(reinterpret_cast<const char*>(compiled.error.data),
                                     compiled.error.len);
        } else {
            std::cerr << " compilation failed";
        }
        std::cerr << "\n";
        return kExitCompileError;
    }
    if (check_only) {
        return 0;
    }

    const std::vector<uint8_t> bytecode(compiled.code.data, compiled.code.data + compiled.code.len);
    kiv_bytes_free(&compiled.code);

    kiv::VM vm(std::cout, opts);
    vm.run(bytecode);
    if (!std::cout.flush()) {
        throw kiv::RuntimeError("cannot write standard output");
    }

    if (show_stats) {
        const auto& s = vm.heap().stats();
        std::cerr << "gc: " << s.collections << " collections, " << s.freed
                  << " objects freed, " << s.live_bytes << " live bytes\n";
    }
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    kiv::VmOptions opts;
    bool check_only = false;
    bool show_stats = false;
    bool parse_options = true;
    std::string path;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (parse_options && arg.size() > 1 && arg[0] == '-') {
            if (arg == "--") {
                parse_options = false;
            } else if (arg == "--check") {
                check_only = true;
            } else if (arg == "--jit") {
                opts.jit = true;
            } else if (arg == "--gc-stress") {
                opts.gc_stress = true;
            } else if (arg == "--gc-stats") {
                show_stats = true;
            } else if (arg == "-h" || arg == "--help") {
                usage(std::cout);
                return 0;
            } else {
                std::cerr << "kiv: unknown option " << arg << "\n";
                usage(std::cerr);
                return kExitUsage;
            }
        } else if (path.empty() && !arg.empty()) {
            path = arg;
        } else {
            usage(std::cerr);
            return kExitUsage;
        }
    }

    if (path.empty()) {
        usage(std::cerr);
        return kExitUsage;
    }
    if (!check_only && opts.jit && !kiv::JitCache::supported()) {
        std::cerr << "kiv: --jit is unavailable in this build\n";
        return kExitUsage;
    }

    try {
        return run(path, opts, check_only, show_stats);
    } catch (const std::exception& e) {
        std::cout.flush();
        std::cerr << path << ": runtime error: " << e.what() << "\n";
        return kExitRuntimeError;
    }
}
