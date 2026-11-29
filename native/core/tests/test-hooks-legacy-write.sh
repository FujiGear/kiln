#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the immediate writer from hooks_gate.cpp, with in-memory copies and a recording Gate queue.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/hooks-legacy-write
mkdir -p "$out"
hooks=$here/../src/services/hooks.cpp
sed -n '/^KilnResult write_now(/,/^}/p' "$here/../src/services/hooks_gate.cpp" > "$out/write_now.inc"
sed -n '/^KilnResult write_bytes(/,/^}/p' "$hooks" > "$out/write_bytes.inc"
sed -n '/^\/\/ Nothing may escape/,/^\/\/ ---- memory/{ /^\/\/ ---- memory/!p; }' "$hooks" > "$out/guarded.inc"
sed -n '/^KilnResult KILN_CALL h_write(/,/^}/p; /^KilnResult KILN_CALL h_write_owned(/,/^}/p' "$hooks" > "$out/dispatch.inc"
# review of Codex R1-04: every other entry that dispatches to the Native tier (its back-end allocates: module_caller,
# owner_caller, the note's buffers, the Gate queue)
sed -n '/^KilnResult KILN_CALL h_read(/,/^}/p; /^KilnResult KILN_CALL h_read_owned(/,/^}/p; /^KilnResult KILN_CALL h_note_owned(/,/^}/p; /^KilnResult KILN_CALL h_patch(/,/^}/p' \
    "$hooks" > "$out/dispatch_tier.inc"
sed -n '/^KilnResult write_bytes(.*);$/p' "$here/../src/services/hooks_internal.h" > "$out/write_decl.inc"
"${CXX:-c++}" -std=c++20 -O1 -Wall -Wextra -Werror -pthread -I"$here/../abi" -I"$out" \
    "$here/hooks_legacy_write_test.cpp" -o "$out/test"
"$out/test"
