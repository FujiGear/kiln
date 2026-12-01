#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds ShroudForge's static profile rebase (MIT, Copyright (c) 2026 bonsaibauer; modules/game-profile-discovery, the
# analysis behind its developer tool kfc-runtime-profile-rebase-report) for Linux, from the fork checkout
# (third_party/shroudforge, or KILN_SHROUDFORGE_SRC), unchanged: shim/ stands in for the Windows SDK's PE structures and
# BCrypt's SHA-256 (OpenSSL), the amalgamated Zydis 4 is Kiln's (native/third_party/safetyhook), nlohmann's json too.
# A local analysis tool: it reads two exe copies and a profile and runs nothing. tools/engine/port.py completes its
# report. Output: ${KILN_OUT:-<repo>/.out}/engine-rebase/sfrebase
#   sfrebase <old.exe> <new.exe> <old profile.json> enshrouded-<side>-<build> <report.json> <new .kfc (its KFC header)>
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
sf=${KILN_SHROUDFORGE_SRC:-$root/third_party/shroudforge}/modules
out=${KILN_OUT:-$root/.out}/engine-rebase
[[ -f $sf/game-profile-discovery/rebase_profile_contract.cpp ]] || {
  echo "no ShroudForge source at $sf (git submodule update --init third_party/shroudforge)" >&2; exit 2; }
mkdir -p "$out/obj"
cc=${CC:-gcc}
cxx=${CXX:-g++}
zydis=$root/native/third_party/safetyhook
inc=(-I"$here/shim" -I"$sf" -I"$root/native/third_party" -I"$zydis")
"$cc" -O2 -c -I"$zydis" "$zydis/Zydis.c" -o "$out/obj/Zydis.o"
for f in rebase_profile_contract prove_profile_layout verify_image_equivalence; do
  "$cxx" -std=c++20 -O2 -DNOMINMAX -DWIN32_LEAN_AND_MEAN "${inc[@]}" -c "$sf/game-profile-discovery/$f.cpp" -o "$out/obj/$f.o"
done
"$cxx" -std=c++20 -O2 "${inc[@]}" -c "$here/main.cpp" -o "$out/obj/main.o"
"$cxx" -o "$out/sfrebase" "$out/obj/"*.o -lcrypto
echo "$out/sfrebase"
