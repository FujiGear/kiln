#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the Gate's core (src/services/gate_core.cpp) against fakes, with ASan/UBSan: tests/gate_core_test.cpp
# (DESIGN 10.4's G1a list) and the report it writes checked as JSON. Build output: $KILN_OUT/core-tests.
#   native/core/tests/test-gate-core.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../abi" -I"$here/../src" -I"$here/../../third_party" -o "$out/gate_core_test" "$here/gate_core_test.cpp" "$here/../src/services/gate_core.cpp"
GATE_REPORT_OUT="$out/gate_report.json" "$out/gate_core_test"
python3 -I -c 'import json,sys; json.load(open(sys.argv[1])); print("gate report: valid JSON")' "$out/gate_report.json"
