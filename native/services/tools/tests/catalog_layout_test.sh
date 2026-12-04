#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "${KILN_OUT:?}"
"${CXX:-c++}" -std=c++20 -I"$here/../../../core/abi" "$here/catalog_layout.cpp" -o "$KILN_OUT/catalog-layout"
"$KILN_OUT/catalog-layout"
