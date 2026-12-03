#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.skills.canvas (0.2.0-dev.32.14): its pure part (canvas_logic.h) on the host, then its sigdb names on read-only
# client exe copies (canvas_sigdb_test.py; skipped without them). No game.
#   native/services/skills/tests/canvas_test.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
out=$KILN_OUT/skills-canvas-test
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -I"$here/.." -I"$here/../../../core/abi" "$here/test_canvas.cpp" -o "$out/test_canvas"
"$out/test_canvas"
python3 -I "$here/canvas_sigdb_test.py" ${KILN_CLIENT_EXE:+"$KILN_CLIENT_EXE"} | tail -n 1
