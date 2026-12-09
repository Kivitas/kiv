#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 kivitas
# Licensed under the GNU GPL v3 or later; see the LICENSE file.
"""Differential fuzzer: the interpreter and the JIT must agree.

Generates random integer programs (locals, nested bounded loops, branches,
calls, prints), runs each one in the interpreter and under --jit at two
thresholds, and reports any difference in output or exit status.

usage: fuzz.py path/to/kiv [count] [first-seed]
"""

import os
import random
import subprocess
import sys
import tempfile

INT_EDGES = ["0", "1", "2", "3", "7", "-5", "1000003", "9223372036854775807", "-9223372036854775807"]
BINOPS = ["+", "-", "*", "==", "!=", "<", "<=", ">", ">="]


def gen_expr(rng, names, depth):
    if depth <= 0 or rng.random() < 0.3:
        if names and rng.random() < 0.6:
            return rng.choice(names)
        return rng.choice(INT_EDGES)
    k = rng.random()
    if k < 0.1:
        return "(-" + gen_expr(rng, names, depth - 1) + ")"
    if k < 0.15:
        return "(!" + gen_expr(rng, names, depth - 1) + ")"
    op = rng.choice(BINOPS)
    return "(" + gen_expr(rng, names, depth - 1) + " " + op + " " + gen_expr(rng, names, depth - 1) + ")"


def gen_block(rng, names, depth, counter, lines, indent, calls):
    pad = "  " * indent
    for _ in range(rng.randint(1, 4)):
        choice = rng.random()
        if choice < 0.25 and depth > 0:
            # A loop with its own counter, so every loop terminates.
            c = "c%d" % counter[0]
            counter[0] += 1
            lines.append(f"{pad}let {c} = 0;")
            lines.append(f"{pad}while {c} < {rng.randint(0, 12)} {{")
            lines.append(f"{pad}  {c} = {c} + 1;")
            gen_block(rng, names + [c], depth - 1, counter, lines, indent + 1, calls)
            lines.append(f"{pad}}}")
        elif choice < 0.4 and depth > 0:
            lines.append(f"{pad}if {gen_expr(rng, names, 2)} {{")
            gen_block(rng, names, depth - 1, counter, lines, indent + 1, calls)
            if rng.random() < 0.5:
                lines.append(f"{pad}}} else {{")
                gen_block(rng, names, depth - 1, counter, lines, indent + 1, calls)
            lines.append(f"{pad}}}")
        elif choice < 0.55 and names:
            v = rng.choice(names)
            if not v.startswith("c"):  # never overwrite a loop counter
                lines.append(f"{pad}{v} = {gen_expr(rng, names, 3)};")
        elif choice < 0.65 and calls:
            lines.append(f"{pad}print helper({gen_expr(rng, names, 1)}, {gen_expr(rng, names, 1)});")
        else:
            lines.append(f"{pad}print {gen_expr(rng, names, 3)};")


def gen_program(seed):
    rng = random.Random(seed)
    lines = []
    calls = rng.random() < 0.5
    if calls:
        lines += [
            "fn helper(p, q) {",
            "  let t = p * 2 - q;",
            "  if t < 0 { return -t; }",
            "  return t + q;",
            "}",
        ]
    names = []
    for i in range(rng.randint(1, 4)):
        lines.append(f"let v{i} = {gen_expr(rng, [], 1)};")
        names.append(f"v{i}")
    gen_block(rng, names, 3, [0], lines, 0, calls)
    lines += [f"print {v};" for v in names]
    return "\n".join(lines) + "\n"


def run(kiv, args, path):
    proc = subprocess.run([kiv, *args, path], capture_output=True, text=True, timeout=60)
    return proc.returncode, proc.stdout


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 64
    kiv = sys.argv[1]
    count = int(sys.argv[2]) if len(sys.argv) > 2 else 200
    first = int(sys.argv[3]) if len(sys.argv) > 3 else 1
    modes = [["--jit", "--jit-threshold", "1"], ["--jit", "--jit-threshold", "5", "--gc-stress"]]

    failures = 0
    with tempfile.TemporaryDirectory() as tmp:
        for seed in range(first, first + count):
            path = os.path.join(tmp, "prog.kiv")
            with open(path, "w") as f:
                f.write(gen_program(seed))
            want = run(kiv, [], path)
            for mode in modes:
                got = run(kiv, mode, path)
                if got != want:
                    failures += 1
                    print(f"MISMATCH seed {seed} with {' '.join(mode)}")
                    break
    print(f"fuzz: {count} programs, {failures} mismatches")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
