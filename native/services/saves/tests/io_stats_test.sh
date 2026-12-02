#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.saves' "saves" section of tick-stats.jsonl on the host, no Wine, no game (io_stats.h, saves-io): what the writer's
# jobs, the world writes' waits and the pump cost per minute, as one JSON object. Output: $KILN_OUT/saves-host-tests.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${KILN_OUT:-$here/../../../build}/saves-host-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra \
    -I"$root/native/core/abi" -I"$root/native/third_party" "$here/io_stats_test.cpp" -o "$out/io_stats_test"
"$out/io_stats_test"
