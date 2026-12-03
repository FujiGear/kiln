#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Portable C/C++ engine suite; run separately on win1 when Python disassembly dependencies are local only.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
out=${KILN_OUT:?set KILN_OUT}/engine-host-test
mkdir -p "$out"
cc=${CC:-gcc}
cxx=${CXX:-g++}
"$cc" -std=c11 -Wall -Wextra -Werror -fsyntax-only -I"$root/native/core/abi" "$here/abi_test.c"
inc=(-I"$here/.." -I"$here/../include" -I"$root/native/core/abi" -I"$root/native/third_party")
src=("$here/../identity.cpp")
resolve=("$here/../resolve.cpp" "$here/host/memory_host.cpp")
gate=("$here/../gate.cpp" "$here/../resource_guard.cpp" "$here/../invoke.cpp" "$here/host/invoke_host.cpp")
for kind in asan tsan; do
  if [[ $kind == asan ]]; then san=(-fsanitize=address,undefined -fno-sanitize-recover=undefined); else san=(-fsanitize=thread); fi
  "$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread "${san[@]}" "${inc[@]}" "$here/identity_test.cpp" "${src[@]}" \
    -o "$out/identity_test_$kind"
  TSAN_OPTIONS=halt_on_error=1:exitcode=66 "$out/identity_test_$kind"
  "$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread "${san[@]}" "${inc[@]}" "$here/resolve_test.cpp" \
    "${resolve[@]}" -o "$out/resolve_test_$kind"
  TSAN_OPTIONS=halt_on_error=1:exitcode=66 "$out/resolve_test_$kind"
  "$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread "${san[@]}" "${inc[@]}" -c "$here/../profiles.cpp" -o "$out/profiles_$kind.o"
  src+=("$out/profiles_$kind.o" "$here/../profile_image.cpp")
  # gate_test replaces operator new/delete (malloc/free) to count allocations inside the critical section
  "$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -Wno-mismatched-new-delete -pthread -DKILN_ENGINE_GATE_TEST_POINTS "${san[@]}" "${inc[@]}" "$here/gate_test.cpp" \
    "${resolve[@]}" "${gate[@]}" "$here/../engine.cpp" "${src[@]}" -o "$out/gate_test_$kind"
  TSAN_OPTIONS=halt_on_error=1:exitcode=66 "$out/gate_test_$kind"
  # resource_guard_test also replaces operator new/delete (no allocation inside a guard or a gate hold)
  "$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -Wno-mismatched-new-delete -pthread -DKILN_ENGINE_GATE_TEST_POINTS "${san[@]}" "${inc[@]}" \
    "$here/resource_guard_test.cpp" "${resolve[@]}" "${gate[@]}" "$here/../engine.cpp" "${src[@]}" -o "$out/resource_guard_test_$kind"
  TSAN_OPTIONS=halt_on_error=1:exitcode=66 "$out/resource_guard_test_$kind"
  # invoke_test also replaces operator new/delete (no allocation on any path of an engine call); its own recipes
  "$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -Wno-mismatched-new-delete -pthread "${san[@]}" "${inc[@]}" \
    "$here/invoke_test.cpp" "${resolve[@]}" "${gate[@]}" "$here/../engine.cpp" "${src[@]}" -o "$out/invoke_test_$kind"
  TSAN_OPTIONS=halt_on_error=1:exitcode=66 "$out/invoke_test_$kind"
  # plugin_host_test sets test recipes through the seam the shipped kiln-engine.dll is built without
  "$cxx" -std=c++20 -O1 -g -Wall -Wextra -Werror -pthread -DKILN_ENGINE_TEST_RECIPES "${san[@]}" "${inc[@]}" "$here/plugin_host_test.cpp" \
    "$here/../engine.cpp" "${src[@]}" "${resolve[@]}" "${gate[@]}" -o "$out/plugin_host_test_$kind"
  TSAN_OPTIONS=halt_on_error=1:exitcode=66 "$out/plugin_host_test_$kind"
  src=("$here/../identity.cpp")
done
