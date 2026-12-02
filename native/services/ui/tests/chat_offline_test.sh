#!/bin/bash
# kiln.ui's offline chat (lane chat-offline; chat_offline.h): the three mid hooks' decisions over fake registers and game
# memory, the line queue and Kiln.Ui's private ops. No game, GPU or Wine. Also run by run.sh.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?}/ui-chat-offline
mkdir -p "$out"
g++ -std=c++20 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined -I"$here/.." -I"$here/../../../core/abi" \
    "$here/chat_offline_test.cpp" -o "$out/chat_offline_test"
"$out/chat_offline_test"
# the same under ThreadSanitizer: the UI thread's pushes against the world tick's takes
g++ -std=c++20 -O1 -g -Wall -Wextra -pthread -fsanitize=thread -I"$here/.." -I"$here/../../../core/abi" \
    "$here/chat_offline_test.cpp" -o "$out/chat_offline_tsan_test"
"$out/chat_offline_tsan_test"
# The actual native logging wrapper, not a copy of its refusal policy (Windows/SEH is outside this function).
python3 -I - "$here/../chat_offline.cpp" "$out/chat_offline_on_send.inc" <<'PY'
from pathlib import Path
import sys
source = Path(sys.argv[1]).read_text()
start = source.index('void on_send(KilnRegisters& r) {')
end = source.index('\nbool symbol(', start)
Path(sys.argv[2]).write_text(source[start:end])
PY
g++ -std=c++20 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined -I"$out" -I"$here/.." -I"$here/../../../core/abi" \
    "$here/chat_offline_log_test.cpp" -o "$out/chat_offline_log_test"
"$out/chat_offline_log_test"
