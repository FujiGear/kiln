#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Production data readers on a native host, with no game, hooks or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/items-host-tests
mkdir -p "$out"
# Fault injection wraps memcpy; fortified inline copies would bypass the wrapper on Ubuntu.
g++ -std=c++20 -O1 -g -U_FORTIFY_SOURCE -pthread -Wall -Wextra -Wno-unused-function -Wno-unused-parameter -Wno-missing-field-initializers \
    -fsanitize=address,undefined -fno-sanitize-recover=undefined -include "$here/respec_sources_host.h" \
    -I"$here/../../content/tests/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
    -ffunction-sections -fdata-sections -fno-builtin-memcpy "$here/station_layout_runtime_test.cpp" "$here/basestock_stub.cpp" "$here/received_tag_stub.cpp" -Wl,--gc-sections,--wrap=memcpy \
    -o "$out/station_layout_runtime_test"
"$out/station_layout_runtime_test"
