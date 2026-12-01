#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# The item the game shows for a new item (shown_self.h, used by newcontent.cpp's client hooks), on the host; then the
# same file under ThreadSanitizer (the hooks read the table on the game's UI thread while world threads change it).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
echo "== shown-self-test (host)"
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    "$here/shown_self_test.cpp" -pthread -o "$out/shown-self-test"
"$out/shown-self-test"
echo "== shown-self-tsan (host, ThreadSanitizer)"
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=thread "$here/shown_self_test.cpp" -pthread -o "$out/shown-self-tsan"
TSAN_OPTIONS="halt_on_error=1 exitcode=66" "$out/shown-self-tsan"
