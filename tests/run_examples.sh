#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 kivitas
# Licensed under the GNU GPL v3 or later; see the LICENSE file.
#
# Runs each tests/examples/*.kiv and compares stdout with the matching .out file.
# Each script runs in the interpreter, under GC stress, and, when this build has
# a JIT, with --jit. Also checks that syntax errors exit 1 and runtime errors exit 2.

set -eu

KIV=${1:?usage: run_examples.sh path/to/kiv yes|no}
JIT=${2:?pass yes or no for JIT support}
HERE=$(cd "$(dirname "$0")" && pwd)
TMP=$(mktemp)
trap 'rm -f "$TMP"' EXIT
fail=0

# check <script> <expected-output-file> [kiv options...]
check() {
    script=$1
    expected=$2
    shift 2
    if ! "$KIV" "$@" "$script" > "$TMP"; then
        echo "FAIL (non-zero exit): kiv $* $script"
        fail=1
        return
    fi
    if ! cmp -s "$expected" "$TMP"; then
        echo "FAIL (output differs): kiv $* $script"
        diff "$expected" "$TMP" || true
        fail=1
    fi
}

# expect_status <status> <script> [kiv options...]
expect_status() {
    want=$1
    script=$2
    shift 2
    set +e
    "$KIV" "$@" "$script" > /dev/null 2>&1
    got=$?
    set -e
    if [ "$got" -ne "$want" ]; then
        echo "FAIL (exit $got, wanted $want): kiv $* $script"
        fail=1
    fi
}

if [ "$JIT" = yes ]; then
    expect_status 0 /dev/null --jit
else
    expect_status 64 /dev/null --jit
fi

for src in "$HERE"/examples/*.kiv; do
    expected="${src%.kiv}.out"
    check "$src" "$expected"
    check "$src" "$expected" --gc-stress
    if [ "$JIT" = yes ]; then
        check "$src" "$expected" --jit
        check "$src" "$expected" --jit --gc-stress
    fi
done

expect_status 1 "$HERE/errors/syntax_error.kiv"
expect_status 2 "$HERE/errors/type_error.kiv"
expect_status 2 "$HERE/errors/condition_type_error.kiv" --gc-stress
if [ "$JIT" = yes ]; then
    expect_status 2 "$HERE/errors/type_error.kiv" --jit
fi

# Check-only mode reports syntax errors without evaluating valid scripts.
check "$HERE/examples/arith.kiv" /dev/null --check
expect_status 0 "$HERE/errors/type_error.kiv" --check
expect_status 1 "$HERE/errors/syntax_error.kiv" --check
expect_status 1 "$HERE/errors/syntax_error.kiv" --disassemble
expect_status 64 /dev/null --check --disassemble
expect_status 66 "$HERE"
expect_status 66 "$HERE/missing.kiv"

if ! "$KIV" --version > "$TMP" || ! grep -Eq '^kiv [0-9]+\.[0-9]+\.[0-9]+$' "$TMP"; then
    echo "FAIL (version)"
    fail=1
fi

if ! printf 'print 3;\n' | "$KIV" - > "$TMP" || [ "$(cat "$TMP")" != 3 ]; then
    echo "FAIL (stdin)"
    fail=1
fi

if ! printf 'print 3;\n' | "$KIV" --disassemble - > "$TMP" ||
   ! printf '0 PUSH_INT 3\n9 PRINT\n10 HALT\n' | cmp -s - "$TMP"; then
    echo "FAIL (disassembly)"
    fail=1
fi
if ! "$KIV" --disassemble "$HERE/errors/type_error.kiv" > "$TMP"; then
    echo "FAIL (disassembly evaluated the script)"
    fail=1
fi

if diagnostic=$(printf '\tprint "é" +;\n' | "$KIV" --check - 2>&1); then
    echo "FAIL (expected a compile error)"
    fail=1
else
    status=$?
    expected=$(printf '%s\n  \tprint "é" +;\n  \t%11s^' '-:1:13: expected an expression' '')
    if [ "$status" -ne 1 ] || [ "$diagnostic" != "$expected" ]; then
        echo "FAIL (source diagnostic)"
        printf '%s\n' "$diagnostic"
        fail=1
    fi
fi

if [ "$fail" -eq 0 ]; then
    echo "examples: all passed (jit: $JIT)"
fi
exit "$fail"
