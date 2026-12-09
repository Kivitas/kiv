# kiv

A small scripting language with a bytecode VM, a mark-and-sweep garbage collector,
and a JIT that compiles hot integer code to native x86-64 or AArch64 machine code.

Copyright (C) 2026 kivitas. Licensed under the GNU General Public License,
version 3 or later. See [LICENSE](LICENSE).

## Layout

| Path | Language | Role |
| --- | --- | --- |
| `frontend/` | Rust | Lexer, parser, AST, bytecode compiler. Exposed as a C ABI (`kiv_compile`). |
| `runtime/` | C++17 | Values, mark-and-sweep heap, stack interpreter with call frames. |
| `jit/` | C++17 + assembly | Region translator, x86-64 and AArch64 emitters, executable pages, trampolines. |
| `include/kiv/` | C / C++ | Shared bytecode definitions and the frontend C header. |
| `src/` | C++17 | Command-line driver. |
| `tests/` | sh, C++ | Example programs with expected output, error-exit checks, unit tests. |
| `bench/` | sh | Benchmark programs and a runner that compares the interpreter with `--jit`. |

The Rust frontend is linked into the C++ binary as a static library. The C ABI
is intentionally small, so the boundary is two functions and a buffer type.

## Language

```
# comments run to end of line
let total = 0;                    # declare a variable (block scoped)
total = total + 1;                # assign
let xs = [1, "two", [3]];         # lists; xs[0] reads, xs[1] = 5; writes
print len(xs);                    # length of a list or string
print repeat(0, 1000);            # a list of 1000 copies of 0

if total < 10 {                   # conditions are integers: 0 is false
  print "small";
} else if total == 10 {
  print "ten";
} else {
  print "large";
}

while total > 0 {
  total = total - 1;
}

fn fib(n) {                       # functions: parameters, return, recursion
  if n < 2 {
    return n;
  }
  return fib(n - 1) + fib(n - 2);
}
print fib(20);
```

- Integers are 64-bit and wrap on overflow. `+ - *`, unary `-`, and `!` (1 if the
  operand is 0, else 0) work on integers. Comparisons `== != < <= > >=` produce 0 or 1.
- `+` also concatenates strings. `==` and `!=` work on any two values; lists
  compare by identity. The ordering comparisons also compare strings.
- A function sees only its parameters and its own locals; it cannot read the
  variables of the code that calls it. A function may be used before it is declared.
  Falling off the end of a function returns 0.
- Type errors, out-of-range indexes and misuse of `len`/`repeat` are runtime errors
  (exit status 2). Syntax errors, undefined names, wrong argument counts, duplicate
  declarations and `return` outside a function are compile errors (exit status 1).
- The compiler folds integer constant expressions, so `print 2 * 3 + 1;` emits one
  constant.

## Building

Requirements: GNU make, a C++17 compiler, and a Rust toolchain with `cargo`.
The Rust frontend has no external crates, so no network access is needed.

```bash
make            # builds build/release/kiv
make test       # Rust tests, C++ unit tests, and the example scripts
make bench      # times bench/*.kiv with and without --jit
make clean
```

Run a script:

```bash
./build/release/kiv tests/examples/functions.kiv
./build/release/kiv --jit --gc-stats bench/loop_sum.kiv
./build/release/kiv --jit --jit-threshold 1 tests/examples/jit_loops.kiv
```

Options: `--jit` (native code for hot regions), `--jit-threshold N` (executions
before a region is compiled, default 16), `--gc-stress` (collect before every
allocation), `--gc-stats` (collector and JIT statistics on stderr).

Make variables: `MODE=release|debug|asan` (the asan build runs AddressSanitizer
and UBSan), `WERROR=1`, `V=1`.

### Cross-building for AArch64

With an AArch64 cross toolchain and the Rust target installed, the whole build
and test suite can run under QEMU user mode:

```bash
make BUILD=build/aarch64 CXX=aarch64-linux-gnu-g++ ARCH=aarch64 \
     RUST_TARGET=aarch64-unknown-linux-gnu \
     RUN="qemu-aarch64 -L /usr/aarch64-linux-gnu" test
```

## Status

- **Frontend (Rust):** variables, blocks, `if`/`else`, `while`, functions, lists,
  strings, comparisons, and constant folding. Unit tests cover precedence, bytecode
  layout, scoping and call errors, and check that the opcode values match the C header.
- **Runtime (C++):** interpreter with call frames and local slots. The collector is
  non-moving and traces lists, so it reclaims cycles and nested structures.
  `--gc-stress` checks that every allocation point keeps its operands reachable.
- **JIT:** x86-64 and AArch64 Linux. A region is any run of integer operations
  starting at a statement boundary: locals, arithmetic, comparisons, `print`, and
  jumps. Loops and conditionals inside the region run as native jumps. A region is
  compiled after `--jit-threshold` executions of its start. Before each run the
  locals it touches are checked to hold integers, so the native code never needs to
  deoptimize. Calls, strings, lists and returns leave the region and run in the
  interpreter.
- **AArch64:** the backend is built and its code runs under QEMU user mode (see
  "Cross-building"). The encodings are checked against LLVM's assembler.
- **Tests:** `make test` runs the Rust unit tests, `tests/unit/codegen_test.cpp`
  (machine-code encodings), `tests/unit/jit_test.cpp` (translates bytecode and runs
  it through the trampoline), and `tests/run_examples.sh` (example outputs in every
  mode, error exit codes, and a check that the JIT compiled regions), and
  `tests/fuzz/fuzz.py`, a differential fuzzer that compares the interpreter and the
  JIT on random programs (`python3 tests/fuzz/fuzz.py build/release/kiv 500`).

## Benchmarks

`make bench` runs each program in `bench/` in the interpreter and with `--jit`, and
checks that the outputs match. Results from one run on x86-64 (wall-clock ms):

| Program | Interpreter | `--jit` | What it measures |
| --- | ---: | ---: | --- |
| `loop_sum` | ~480 | ~17 | a hot integer loop, native end to end |
| `fib` | ~20 | ~19 | call-heavy recursion, interpreted in both modes |
| `sieve` | ~45 | ~43 | list indexing and stores, interpreted |
| `gc_churn` | ~53 | ~57 | allocation and collection of short-lived lists |
| `strings` | ~6 | ~7 | string concatenation |

Results vary between machines; the ratio is what matters.

## Design notes and next steps

- Calls, strings and lists are not yet compiled. Supporting them would mean
  calling back into the runtime from native code, or deoptimizing in the middle of a
  region. Both are larger changes than the current design.
- A region can only exit at a statement boundary, so a loop whose body calls a
  function runs its straight-line part natively and the rest in the interpreter.
- The collector is non-moving and has no generations. Pauses grow with the live heap.
- The C ABI was chosen over the `cxx` crate to keep the boundary dependency-free.
