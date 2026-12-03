#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The Windows runner's native suite adapter; every executable here is a host fixture, never a game image.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
bash "$here/test-ammo.sh" "${KILN_OUT:?}/ammo"
KILN_OUT="$KILN_OUT/catalog" bash "$here/catalog_layout_test.sh"
