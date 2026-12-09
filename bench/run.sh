#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (C) 2026 kivitas
# Licensed under the GNU GPL v3 or later; see the LICENSE file.
#
# Times each bench/*.kiv program in the interpreter and with --jit, and checks
# that both modes print the same output. Times are wall-clock milliseconds for
# one run, so treat small differences as noise.
#
# usage: sh bench/run.sh path/to/kiv

set -eu

KIV=${1:?usage: run.sh path/to/kiv}
HERE=$(cd "$(dirname "$0")" && pwd)

printf '%-14s %12s %12s  %s\n' benchmark interp_ms jit_ms output
status=0
for src in "$HERE"/*.kiv; do
    name=$(basename "$src" .kiv)

    t0=$(date +%s%3N)
    out_interp=$("$KIV" "$src")
    t1=$(date +%s%3N)
    out_jit=$("$KIV" --jit "$src")
    t2=$(date +%s%3N)

    if [ "$out_interp" = "$out_jit" ]; then
        check=same
    else
        check=DIFFERENT
        status=1
    fi
    printf '%-14s %12d %12d  %s\n' "$name" $((t1 - t0)) $((t2 - t1)) "$check"
done
exit "$status"
