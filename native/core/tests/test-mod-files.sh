#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Portable test of the process-bound managed/native content-directory handoff. No game or Windows runtime.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/mod-files-tests
mkdir -p "$out"
"${CXX:-c++}" -std=c++20 -Wall -Wextra -Werror -I "$here/../abi" -I "$here/../../third_party" \
    "$here/mod_files_test.cpp" -o "$out/mod-files-test"
"$out/mod-files-test" "$out/fixture"
