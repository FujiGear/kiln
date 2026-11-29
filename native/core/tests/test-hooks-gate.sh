#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds hooks_gate_test.exe (kiln.hooks' Native tier through the Gate, G5a: hooks_gate.cpp with the real Gate core and
# service) and runs it under plain Wine (a scratch prefix under $KILN_OUT; no game, no window). Exit code 0 = passed.
#   KILN_OUT=<build dir> native/core/tests/test-hooks-gate.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
export KILN_OUT=${KILN_OUT:-$here/../../build}
"$here/../../build.sh" hooks_gate_test >/dev/null
export WINEPREFIX=$KILN_OUT/hooksgate-pfx WINEDEBUG=-all WINEDLLOVERRIDES="mscoree=;mshtml=;winedbg.exe=d"
# no window may reach the desktop: an unset WAYLAND_DISPLAY means the desktop's wayland-0
unset DISPLAY; export WAYLAND_DISPLAY=kiln-no-display
mkdir -p "$WINEPREFIX"
[[ -f $WINEPREFIX/system.reg ]] || wine wineboot -i >/dev/null 2>&1
timeout -k 10 "${KILN_HOOKS_TEST_LIMIT:-300}" wine "$KILN_OUT/cmake/bin/hooksv2/hooks_gate_test.exe"
