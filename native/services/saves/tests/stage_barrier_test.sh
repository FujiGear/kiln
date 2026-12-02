#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The world-write barrier's bounded waits, shutdown cap and ticket ordering on the host; no Wine or game.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../../build}/saves-host-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra \
    "$here/stage_barrier_test.cpp" -o "$out/stage_barrier_test"
"$out/stage_barrier_test"
