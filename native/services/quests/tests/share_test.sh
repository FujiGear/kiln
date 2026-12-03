#!/usr/bin/env bash
# kiln.knowledge's shared progression core (share_core.h, since 0.2.0-dev.32.13): the step budget, one id's plan, the
# catch-ups and their book, on the host (no game, no Wine).   native/services/quests/tests/share_test.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=/tmp/kiln-quests-tests}"
out=$KILN_OUT/quests-share
mkdir -p "$out"
${CXX:-g++} -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
    -I"$here/.." -I"$here/../../../core/abi" "$here/share_test.cpp" -o "$out/share_test"
ASAN_OPTIONS=detect_leaks=0 "$out/share_test"
