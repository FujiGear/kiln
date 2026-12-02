#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Pure observation/verdict separation; no game, ASan/UBSan.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/skills-host-test
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  "$here/test_login_diagnostic.cpp" -o "$out/test_login_diagnostic"
"$out/test_login_diagnostic"
