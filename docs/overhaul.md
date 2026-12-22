# Kiv overhaul plan

| Phase | Work | Completion check |
| --- | --- | --- |
| 1. Baseline | Build the existing release, run the original tests, and ignore generated files. | Existing scripts and frontend tests pass. |
| 2. Language and runtime | Add lexical bindings, assignment, comparisons, integer negation, branches, and loops. Keep local strings reachable during collection. | New programs pass with the interpreter, GC stress, and JIT enabled. |
| 3. CLI and verification | Support stdin and a compile-only check, make interpreter-only builds selectable, and run the build matrix in GitHub Actions. Check that native expressions preserve interpreter results. | Release, debug, sanitizer, and interpreter-only builds pass the suite. |
| 4. Documentation and delivery | Document syntax, CLI behavior, and the bytecode contract. Publish the verified commits to the default branch. | GitHub shows the completed commits and documentation on `main`. |

Functions and new heap object types are outside this overhaul. The x86-64 JIT continues to accelerate standalone integer print expressions.
