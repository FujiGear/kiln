#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.skills (dev.32 G6b): links between game nodes built into the expanded skill tree (tree_links_test.cpp: tree.cpp over a
# made-up resource), on the host.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/skills-host-test
mkdir -p "$out"
echo "== tree-links-test (host)"
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  -I"$here/.." -I"$here/../../../core/abi" -I"$here/../../../third_party" "$here/tree_links_test.cpp" "$here/../tree.cpp" \
  -o "$out/tree-links-test"
"$out/tree-links-test"
