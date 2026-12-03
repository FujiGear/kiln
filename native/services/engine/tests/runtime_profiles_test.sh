#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${KILN_OUT:?set KILN_OUT}/runtime-profiles
mkdir -p "$out"
for kind in address thread; do
  "${CXX:-g++}" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize="$kind",undefined \
    -fno-sanitize-recover=undefined -I"$root/native/core/abi" -I"$root/native/third_party" -I"$here/.." \
    "$here/runtime_profiles_test.cpp" "$here/../identity.cpp" "$here/../profiles.cpp" "$here/../profile_image.cpp" -o "$out/profiles_$kind"
  scratch=$(mktemp -d "$out/fixtures.XXXXXX")
  TSAN_OPTIONS=halt_on_error=1:exitcode=66 "$out/profiles_$kind" "$root/sigdb/engine" "$scratch"
  rm -rf -- "$scratch"
done
