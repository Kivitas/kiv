// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 kivitas
// Licensed under the GNU GPL v3 or later; see the LICENSE file.

#include <charconv>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

#include <kiv/frontend.h>

#include "disassemble.h"
#include "jit.h"
#include "vm.h"

namespace {

constexpr int kExitCompileError = 1;
constexpr int kExitRuntimeError = 2;
constexpr int kExitUsage = 64;
constexpr int kExitNoInput = 66;

enum class Mode { Run, Check, Disassemble };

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
          "  --disassemble show bytecode without running the script\n"
          "  --jit         compile integer expressions to x86-64 machine code\n"
          "  --gc-stress   run the garbage collector before every allocation\n"
          "  --gc-stats    print collector statistics to stderr\n"
          "  -V, --version show the Kiv version\n"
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
    // Some standard libraries report EOF when reading a directory.
    std::error_code error;
    if (std::filesystem::is_directory(path, error)) {
        return false;
    }
    std::ifstream file(path, std::ios::binary);
    return file && read_source(file, source);
}

bool take_position(std::string_view& message, size_t& position) {
    const size_t colon = message.find(':');
    if (colon == std::string_view::npos || colon == 0) {
        return false;
    }
    const char* end = message.data() + colon;
    const auto parsed = std::from_chars(message.data(), end, position);
    if (parsed.ec != std::errc{} || parsed.ptr != end || position == 0) {
        return false;
    }
    message.remove_prefix(colon + 1);
    return true;
}

void print_compile_error(const std::string& path, std::string_view source, const KivBytes& error) {
    if (error.len == 0) {
        std::cerr << path << ": compilation failed\n";
        return;
    }
    const std::string_view diagnostic(reinterpret_cast<const char*>(error.data), error.len);
    auto message = diagnostic;
    size_t line = 0;
    size_t column = 0;
    if (!take_position(message, line) || !take_position(message, column)) {
        std::cerr << path << ": " << diagnostic << '\n';
        return;
    }
    std::cerr << path << ':' << diagnostic << '\n';

    for (size_t remaining = line; remaining > 1; --remaining) {
        const size_t end = source.find('\n');
        if (end == std::string_view::npos) {
            return;
        }
        source.remove_prefix(end + 1);
    }
    auto excerpt = source.substr(0, source.find('\n'));
    if (!excerpt.empty() && excerpt.back() == '\r') {
        excerpt.remove_suffix(1);
    }

    std::string caret;
    std::cerr << "  ";
    for (unsigned char byte : excerpt) {
        // The frontend counts Unicode scalars, so continuation bytes add no column.
        if (column > 1 && (byte & 0xC0) != 0x80) {
            caret.push_back(byte == '\t' ? '\t' : ' ');
            --column;
        }
        if ((byte < 0x20 && byte != '\t') || byte == 0x7F) {
            std::cerr << '?';
        } else {
            std::cerr << static_cast<char>(byte);
        }
    }
    std::cerr << "\n  " << caret << "^\n";
}

void flush_output() {
    if (!std::cout.flush()) {
        throw kiv::RuntimeError("cannot write standard output");
    }
}

int run(const std::string& path, kiv::VmOptions opts, Mode mode, bool show_stats) {
    std::string source;
    if (!read_path(path, source)) {
        std::cerr << "kiv: cannot read " << path << "\n";
        return kExitNoInput;
    }

    FrontendResult compiled;
    const auto* bytes = reinterpret_cast<const uint8_t*>(source.data());
    if (kiv_compile(bytes, source.size(), &compiled.code, &compiled.error) != 0) {
        print_compile_error(path, source, compiled.error);
        return kExitCompileError;
    }
    if (mode == Mode::Check) {
        return 0;
    }

    const std::vector<uint8_t> bytecode(compiled.code.data, compiled.code.data + compiled.code.len);
    kiv_bytes_free(&compiled.code);
    if (mode == Mode::Disassemble) {
        kiv::disassemble(bytecode, std::cout);
        flush_output();
        return 0;
    }

    kiv::VM vm(std::cout, opts);
    vm.run(bytecode);
    flush_output();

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
    Mode mode = Mode::Run;
    bool show_stats = false;
    bool parse_options = true;
    std::string path;

    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (parse_options && arg.size() > 1 && arg[0] == '-') {
            if (arg == "--") {
                parse_options = false;
            } else if (arg == "--check" || arg == "--disassemble") {
                const Mode requested = arg == "--check" ? Mode::Check : Mode::Disassemble;
                if (mode != Mode::Run && mode != requested) {
                    std::cerr << "kiv: --check and --disassemble cannot be combined\n";
                    return kExitUsage;
                }
                mode = requested;
            } else if (arg == "--jit") {
                opts.jit = true;
            } else if (arg == "--gc-stress") {
                opts.gc_stress = true;
            } else if (arg == "--gc-stats") {
                show_stats = true;
            } else if (arg == "-V" || arg == "--version") {
                std::cout << "kiv " << kiv_version() << '\n';
                return 0;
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
    if (mode == Mode::Run && opts.jit && !kiv::JitCache::supported()) {
        std::cerr << "kiv: --jit is unavailable in this build\n";
        return kExitUsage;
    }

    try {
        return run(path, opts, mode, show_stats);
    } catch (const std::exception& e) {
        std::cout.flush();
        std::cerr << path << ": runtime error: " << e.what() << "\n";
        return kExitRuntimeError;
    }
}
