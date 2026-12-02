#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Issue 44 phases 3 and 4 (lane chat-click-native) on the host (no game, no Wine): clickable lines' geometry and
# invariants (chat_click.h) and the chat log's store (chat_log.h); the sigdb names they read are gated by their features.
# Also run by run.sh; on win1: tools/win1 native <wt> ui/chat_click.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
out=$KILN_OUT/ui-chat-click-test
mkdir -p "$out"
for t in chat_click_test chat_log_test; do
    g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
        "$here/$t.cpp" -o "$out/$t"
    "$out/$t"
done
PYTHONDONTWRITEBYTECODE=1 python3 "$here/chat_click_sigdb_test.py"
echo "chat_click: all checks passed"
