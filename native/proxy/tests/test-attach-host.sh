#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host-only execution of the proxy's attach and failed-gate fallback. No Windows binary or DLL is run.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/proxy-attach-test
mkdir -p "$out"
python3 -I - "$here/../dinput8.cpp" "$out/attach_host.inc" <<'PY'
from pathlib import Path
import sys
src = Path(sys.argv[1]).read_text()
start = src.index('void attach() {')
worker = src.find('DWORD WINAPI fallback_chain(')
if 0 <= worker < start:
    start = worker
end = src.index('// ---- GetdfDIJoystick fallback:', start)
Path(sys.argv[2]).write_text(src[start:end])
PY
"${CXX:-clang++}" -std=c++20 -O1 -g -Wall -Wextra -Werror -Wno-unused-function -fsanitize=address,undefined \
    -I"$out" "$here/attach_host_test.cpp" -o "$out/attach_host_test"
"$out/attach_host_test"
