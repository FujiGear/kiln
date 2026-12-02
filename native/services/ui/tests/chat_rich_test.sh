#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Issue 44 phase 2: kiln.ui's rich chat lines on the host (no game, no Wine): the RichLine decoder (every cap, strict
# UTF-8, the shared byte vector), the markup builder (escaping, the build's tags only, images, the cap, colours), the
# cache, pins, crash guard and switches, and a fake end-to-end of the two hooks in the chat line renderer.
# Phase 5 (chat_colors.h): the name colour table, the extra styles' checks against a fake bundle, the three colour hooks.
# Also run by run.sh; on win1: tools/win1 native <wt> ui/chat_rich.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=$here/../../../build}"
out=$KILN_OUT/ui-chat-rich-test
mkdir -p "$out"
for t in chat_rich_keys_test chat_rich_wire_test chat_rich_markup_test chat_rich_cache_test chat_rich_hooks_test chat_colors_test; do
    g++ -std=c++20 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
        "$here/$t.cpp" -o "$out/$t"
    "$out/$t"
done
# the sigdb names are gated by chat.ui.rich / images / linecolor; with client exes (KILN_CLIENT_EXES=a:b:c or
# KILN_CLIENT_EXE, read only) they resolve and a broken capture turns off only its own feature
PYTHONDONTWRITEBYTECODE=1 python3 "$here/chat_colors_guard_test.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$here/chat_rich_sigdb_test.py"
PYTHONDONTWRITEBYTECODE=1 python3 "$here/chat_colors_sigdb_test.py"
echo "chat_rich: all checks passed"
