#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host test of the Gate's actions framework (lane G10: src/gate_actions.h, src/services/gate_actions_store.cpp) over the
# real Gate core (src/services/gate_core.cpp) with ASan/UBSan: tests/gate_actions_test.cpp. Build output:
# $KILN_OUT/core-tests.
#   native/core/tests/test-gate-actions.sh
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../abi" -I"$here/../src" -I"$here/../../third_party" -o "$out/gate_actions_test" "$here/gate_actions_test.cpp" \
    "$here/../src/services/gate_actions_store.cpp" "$here/../src/services/gate_core.cpp"
"$out/gate_actions_test"
# the event writers (src/gate_events.h) over the same core
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined \
    -I"$here/../abi" -I"$here/../src" -I"$here/../../third_party" -o "$out/gate_events_test" "$here/gate_events_test.cpp" \
    "$here/../src/services/gate_core.cpp"
"$out/gate_events_test"
# the per-use counters (src/gate_counter.h) and Kind::flush under ThreadSanitizer: workers bump while the turn flushes
"$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -fsanitize=thread \
    -I"$here/../abi" -I"$here/../src" -I"$here/../../third_party" -o "$out/gate_counter_tsan_test" "$here/gate_counter_tsan_test.cpp" \
    "$here/../src/services/gate_core.cpp"
TSAN_OPTIONS="halt_on_error=1 second_deadlock_stack=1 ${TSAN_OPTIONS:-}" "$out/gate_counter_tsan_test"
# the public header alone, as C11 and C++20, host and Windows x64 layout (its static asserts are the layout)
for target in "" "--target=x86_64-pc-windows-msvc"; do
    printf '#include "services/kiln_gate_actions.h"\nint main(void) { return 0; }\n' > "$out/gate_actions_abi.c"
    clang -std=c11 -fsyntax-only -Wall -Werror $target -I"$here/../abi" "$out/gate_actions_abi.c"
    clang++ -std=c++20 -fsyntax-only -Wall -Werror $target -I"$here/../abi" -x c++ "$out/gate_actions_abi.c"
done
echo "kiln_gate_actions.h: C11 and C++20, host and Windows x64: OK"
