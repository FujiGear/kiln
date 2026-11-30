#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host-only handler timing, snapshots and tick-stats JSON, with ASan/UBSan. Never runs a Windows artifact.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
# Exercise the actual allocation-failure forwarding path with a host failure injector, not a second copy of it.
python3 -I - "$here/../src/services/hooks_chain.cpp" "$out/hooks_timing_prepare.g.h" <<'PY'
import pathlib, sys
source = pathlib.Path(sys.argv[1]).read_text()
dispatch = source[source.index('extern "C" void kiln_hk_typed_dispatch('):]
pathlib.Path(sys.argv[2]).write_text(dispatch[dispatch.index('    try {'):dispatch.index('    if (!link->live.load')])
PY
"${CXX:-clang++}" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread \
    -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$here/../abi" -I"$here/../src" -I"$out" "$here/hooks_timing_test.cpp" "$here/../src/tasks_stats.cpp" \
    -o "$out/hooks_timing_test"
"$out/hooks_timing_test" "$here/../src/services/hooks_chain.cpp" "$here/../src/tick.cpp"
