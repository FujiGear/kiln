#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -uo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?}; mkdir -p "$out"
rc=0
for name in ammo_sources held_observer; do
    "${CXX:-c++}" -std=c++20 -pthread -D__fastcall= -I"$here/../../../core/abi" -I"$here/../include" -I"$here/../../../third_party" \
        "$here/$name.cpp" "$here/../policy.cpp" -o "$out/$name" && "$out/$name" || rc=1
done
exit "$rc"
