#!/usr/bin/env bash
# Host checks of rule publication, ABI compatibility, Shroud floors, client ray guards and the flight, NoClip, creative,
# glider-steering, NoGlider and fall-speed, build-cursor and local-viewer HUD distance hooks, the landing read (0.2.0-dev.32.17), tool tuning, and the altar count's stages.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/rules-guards
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
"$cxx" -std=c++20 -O2 -Wall -Wextra -Wno-unused-function -pthread -I"$here/../../core/abi" -o "$out/rules_test" "$here/rules_test.cpp"
"$out/rules_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -I"$here/../../core/abi" -o "$out/tool_tuning_test" "$here/tool_tuning_test.cpp"
"$out/tool_tuning_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Wno-unused-function -pthread -I"$here/tests/stubs" -I"$here/../../core/abi" \
    -o "$out/tuning_hook_test" "$here/tuning_hook_test.cpp"
"$out/tuning_hook_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -o "$out/creative_math_test" "$here/creative_math_test.cpp"
"$out/creative_math_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -o "$out/flight_math_test" "$here/flight_math_test.cpp"
"$out/flight_math_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Wno-unused-function -pthread -I"$here/tests/stubs" -I"$here/../../core/abi" \
    -o "$out/flight_hook_test" "$here/flight_hook_test.cpp"
"$out/flight_hook_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Wno-unused-function -pthread -I"$here/tests/stubs" -I"$here/../../core/abi" \
    -o "$out/noclip_hook_test" "$here/noclip_hook_test.cpp"
"$out/noclip_hook_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Wno-unused-function -pthread -I"$here/tests/stubs" -I"$here/../../core/abi" \
    -o "$out/steer_hook_test" "$here/steer_hook_test.cpp"
"$out/steer_hook_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Wno-unused-function -pthread -I"$here/tests/stubs" -I"$here/../../core/abi" \
    -o "$out/falls_hook_test" "$here/falls_hook_test.cpp"
"$out/falls_hook_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Wno-unused-function -pthread -I"$here/tests/stubs" -I"$here/../../core/abi" \
    -o "$out/landing_hook_test" "$here/landing_hook_test.cpp"
"$out/landing_hook_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Wno-unused-function -pthread -I"$here/tests/stubs" -I"$here/../../core/abi" \
    -o "$out/cursor_hook_test" "$here/cursor_hook_test.cpp"
"$out/cursor_hook_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Wno-unused-function -pthread -I"$here/tests/stubs" -I"$here/../../core/abi" \
    -o "$out/view_ranges_hook_test" "$here/view_ranges_hook_test.cpp"
"$out/view_ranges_hook_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Wno-unused-function -pthread -I"$here/tests/stubs" -I"$here/../../core/abi" \
    -I"$here/../../plugins/flame/include" -o "$out/creative_hook_test" "$here/creative_hook_test.cpp"
"$out/creative_hook_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -Wno-unused-function -pthread -I"$here/tests/stubs" -I"$here/../../core/abi" \
    -o "$out/base_count_test" "$here/base_count_test.cpp"
"$out/base_count_test"
"$cxx" -std=c++20 -O2 -Wall -Wextra -pthread -I"$here/tests/stubs" -I"$here/../../core/abi" \
    -o "$out/pide_test" "$here/../items/tests/pide_test.cpp"
"$out/pide_test"
