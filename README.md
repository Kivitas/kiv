# Kiv

Kiv is a small scripting language with a Rust compiler, a C++ bytecode VM, a
mark-and-sweep garbage collector, and an optional x86-64 JIT.

## Quick start

Install GNU Make, a C++17 compiler, and stable Rust with Cargo. The compiler uses
only the Rust standard library, so building Kiv does not require fetching crates.

```sh
make
./build/release/kiv tests/examples/functions.kiv
printf 'print "hello, " + "world";\n' | ./build/release/kiv -
make test
```

```kiv
fn factorial(n) {
    if n <= 1 {
        return 1;
    }
    return n * factorial(n - 1);
}

print factorial(6);  # 720
```

See the [language reference](docs/language.md) for syntax, scoping rules, and
operator behavior.

## Command line

```text
kiv [options] [--] <script.kiv | ->
```

| Option | Behavior |
| --- | --- |
| `-` | Read source from standard input. |
| `--` | Treat subsequent arguments as operands, including filenames starting with `-`. |
| `--check` | Compile the script and report compile errors without executing it. |
| `--disassemble` | Compile and list bytecode on standard output. |
| `-V`, `--version` | Show the installed Kiv version. |
| `--jit` | Enable native compilation of supported integer print expressions on Linux/x86-64 builds with the JIT enabled. |
| `--gc-stress` | Collect before every string allocation. |
| `--gc-stats` | Print collection counts, freed objects, and currently accounted heap bytes to standard error after execution. |
| `-h`, `--help` | Show usage. |

Use either `--check` or `--disassemble` to inspect a script. Both skip
execution, and each can read from a file or standard input.

Output from `print` goes to standard output. Diagnostics go to standard error.
Exit codes are `0` for success, `1` for a compile error, `2` for a runtime
error, `64` for invalid usage, and `66` for unreadable input.

## Development

```sh
make test WERROR=1
make test MODE=debug WERROR=1
make test MODE=asan WERROR=1
make test JIT=0 WERROR=1
cargo fmt --manifest-path frontend/Cargo.toml --check
cargo clippy --manifest-path frontend/Cargo.toml --locked --all-targets -- -D warnings
```

Builds use `build/<mode>/kiv`, with a `-nojit` suffix on the directory for
`JIT=0`. Sanitizer mode instruments the C++ components with AddressSanitizer
and UndefinedBehaviorSanitizer. CI also builds and tests the interpreter
with Clang on macOS. Use `make help` for build options, including
installation and cleanup.

| Path | Role |
| --- | --- |
| `frontend/` | Rust lexer, parser, bytecode compiler, and C ABI. |
| `include/kiv/` | Public C ABI header and shared opcode definitions. |
| `runtime/` | C++ value types, heap, and interpreter. |
| `jit/` | Linux/x86-64 native emitter and assembly trampoline. |
| `src/` | Command-line driver. |
| `tests/` | Runtime checks and language examples with expected output. |

See the [runtime and bytecode notes](docs/runtime.md) and the
[overhaul plan](docs/overhaul.md).

Copyright (C) 2026 kivitas. Licensed under the GNU General Public License,
version 3 or later. See [LICENSE](LICENSE).
