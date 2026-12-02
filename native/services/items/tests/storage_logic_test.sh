#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Player storage's bounded logic on the host, no Wine, no game: the KPS1 witness vectors, the model, the client guard's
# action check and the character page ranges a capture leaves (tests/storage_logic_test.cpp; storage-host.sh runs the
# same test with clang and the client guard's types too). Output: $KILN_OUT/items-host-tests.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${KILN_OUT:-$here/../../../build}/items-host-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$root/native/core/abi" -I"$root/native/third_party" "$here/storage_logic_test.cpp" -o "$out/storage_logic_test"
"$out/storage_logic_test" "$root/tests/fixtures/player-storage/witness-vectors.json"
