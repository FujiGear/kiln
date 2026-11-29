#!/bin/bash
# registry.json's "assets" member (registry/assets_section.h, review of G12): the splice, and when kiln.content rewrites the
# file because the asset registry changed after the last report (a start where no mod uses the registry included).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?}/content-tests
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined -I"$here/../registry" \
  "$here/assets_section_test.cpp" -o "$out/assets-section-test"
"$out/assets-section-test"
