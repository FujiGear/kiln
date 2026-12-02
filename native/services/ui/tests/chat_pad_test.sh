#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Issue 44 phase 5 (lane chat-pad) on the host (no game, no Wine): a controller's buttons in the game's chat field
# (chat_keys.h Router::pad), also under ThreadSanitizer (the pad's polling threads against the UI thread), and the sigdb
# names of the pad's keyboard request (chat.ui.padkeyboard). Also run by run.sh; on win1: tools/win1 native <wt> ui/chat_pad.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
export KILN_OUT
out=$KILN_OUT/ui-chat-pad-test
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=all \
    "$here/chat_pad_test.cpp" -o "$out/chat_pad_test"
"$out/chat_pad_test"
g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=thread "$here/chat_pad_test.cpp" -o "$out/chat_pad_tsan_test"
"$out/chat_pad_tsan_test"
PYTHONDONTWRITEBYTECODE=1 python3 -I "$here/chat_pad_dispatch_test.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$here/chat_pad_sigdb_test.py"
echo "chat_pad: all checks passed"
