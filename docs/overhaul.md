# Kiv overhaul plan

| Phase | Work | Completion check |
| --- | --- | --- |
| 1. Baseline | Build the existing release, run the original tests, and ignore generated files. | Existing scripts and frontend tests pass. |
| 2. Language and runtime | Add lexical bindings, assignment, comparisons, integer negation, branches, and loops. Keep local strings reachable during collection. | New programs pass with the interpreter, GC stress, and JIT enabled. |
| 3. CLI and verification | Support stdin and a compile-only check, make interpreter-only builds selectable, and run the build matrix in GitHub Actions. Check that native expressions preserve interpreter results. | Release, debug, sanitizer, and interpreter-only builds pass the suite. |
| 4. Documentation and delivery | Document syntax, CLI behavior, and the bytecode contract. Publish the verified commits to the default branch. | GitHub shows the completed commits and documentation on `main`. |

Functions and new heap object types are outside this overhaul. The x86-64 JIT continues to accelerate standalone integer print expressions.

## Kiv 0.2

Kiv 0.2 turns scripts with loops into programs with named, reusable routines.
It also adds tools for understanding what a script compiles to and where a
compile error occurred.

| Phase | Deliverable | Completion check |
| --- | --- | --- |
| 1. Baseline and scope | Verify the starting revision and review the compiler, VM, and CLI in parallel. | The original tests pass before integration. |
| 2. Functions and scopes | Add named functions, forward calls, recursion, parameters, returns, and loop exits. Specify lexical scope and make suspended caller values visible to the collector. | Run recursion, mutual recursion, shadowing, early returns, and nested loops with GC stress and JIT enabled. |
| 3. Native execution and tooling | Add native integer comparisons, a bytecode listing, source excerpts for diagnostics, and a version command. | Check native comparison results against the interpreter, including signed boundaries. Verify the CLI modes and bytecode listing. |
| 4. Portability and delivery | Expand CI to macOS and Clang. Document semantics and the runtime frame layout, then publish the phased commits. | Run the local build matrix and verify the published GitHub Actions jobs. |

Function declarations are script-level and calls resolve statically. A function
can call any declared function and accesses its own parameters and locals.
Closures, modules, and imports are future language features.
