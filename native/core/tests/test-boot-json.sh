#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of state/boot.json's text and kiln.json "unloadAtExit"'s text in the boot log. Cuts the pure block between
# "boot-json:begin" and "boot-json:end" out of native/core/src/boot.cpp as it is, builds boot_json_test.cpp around it
# with the host's C++ compiler and runs it. Exit code 0 = every check passed. No Wine and no game are needed.
#   native/core/tests/test-boot-json.sh
# Env: KILN_OUT               build dir (default native/build); the test goes to $KILN_OUT/boot-json-test
#      KILN_BOOT_JSON_SRC     another boot.cpp to cut the block from (to see a broken rule fail)
#      CXX                    the host compiler (default c++)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
src=${KILN_BOOT_JSON_SRC:-$here/../src/boot.cpp}
out=${KILN_OUT:-$here/../../build}/boot-json-test
mkdir -p "$out"
sed -n '/^\/\/ boot-json:begin$/,/^\/\/ boot-json:end$/p' "$src" >"$out/boot_json_block.inc"
[[ -s $out/boot_json_block.inc ]] || { echo "no boot-json block in $src" >&2; exit 2; }
"${CXX:-c++}" -std=c++20 -O1 -Wall -Wextra -Werror -I "$out" -I "$here/../../third_party" "$here/boot_json_test.cpp" \
    -o "$out/boot_json_test"
"$out/boot_json_test"
# Exercise the production generator with controlled entropy providers. Only random_device is substituted; its failed
# constructor is the path that must not synthesize an id from clocks or a recycled PID.
python3 -I - "$src" "$out/boot_id_random.inc" <<'PY'
import pathlib, sys
code = pathlib.Path(sys.argv[1]).read_text()
start = code.index("std::string new_boot_id() {")
end = code.index("\n}\n", start) + 3
pathlib.Path(sys.argv[2]).write_text(code[start:end].replace("std::random_device", "TestRandom"))
PY
"${CXX:-c++}" -std=c++20 -O1 -Wall -Wextra -Werror -I "$out" -I "$here/../../third_party" \
    "$here/boot_id_random_test.cpp" -o "$out/boot_id_random_test"
"$out/boot_id_random_test"
# Every native refusal detail must remain within the boot report's closed schema.
python3 -I - "$src" "$here/../../../schema/state-boot.schema.json" <<'PY'
import json, pathlib, re, sys
source = pathlib.Path(sys.argv[1]).read_text()
array = source.split('const char* const kChainDetail[] = {', 1)[1].split('};', 1)[0]
allowed = json.loads(pathlib.Path(sys.argv[2]).read_text())["properties"]["chain"]["items"]["properties"]["detail"]["enum"]
assert all(s in allowed for s in re.findall(r'"([^"]*)"', array)), array
print("boot refusal detail schema: passed")
PY
