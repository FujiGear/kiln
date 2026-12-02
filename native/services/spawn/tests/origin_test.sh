#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.spawn's origin() (origin.h, since 0.2.0-dev.32.12): every create path records its maker (Spawn.Item's spawn_item,
# NO_TRACK as EMF's give_item, spawn_by as EMF's spawn_ex, spawn, the Gate's action), and the record answers only while
# the entity under the id is the one made (despawn, id reuse, another world). The real spawn.cpp over a fake engine and
# a fake kiln.world (tests/origin_test.cpp), on the host: no Wine, no game. Output: $KILN_OUT/spawn-tests.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-/tmp/kiln-spawn-tests}/spawn-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -pthread -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined ${ORIGIN_TEST_FLAGS:-} \
    -I"$here/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" -I"$here/.." \
    "$here/origin_test.cpp" "$here/../catalog.cpp" "$here/../tracker.cpp" -o "$out/origin-test"
ASAN_OPTIONS=detect_leaks=0 "$out/origin-test"
