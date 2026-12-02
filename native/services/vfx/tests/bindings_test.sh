#!/usr/bin/env bash
# The particle modules' binding layouts (cook/bindings.json, cook/bindings.cpp): the native test against the game's lists
# (tests/fixtures), the starter modules on the CPU harness for every known layout, and kiln-vfxcook's fingerprint. No game, no GPU.
#   KILN_OUT=<dir> native/services/vfx/tests/bindings_test.sh
set -uo pipefail
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../../.." && pwd)
: "${KILN_OUT:?set KILN_OUT}"
export KILN_OUT
out=$KILN_OUT/vfx-bindings-test
mkdir -p "$out"
# The fingerprint suite is fixture-only: never probe the installed game, including on a runner.
export KILN_TEST_GAME="$out/no-installed-game"
failed=()
step() { local n=$1; shift; echo "== $n"; if "$@"; then echo "== $n: ok"; else echo "== $n: FAILED"; failed+=("$n"); return 1; fi; }

step fixtures python3 -I "$here/fixtures/gpc_fixtures.py" check
tool=$("$root/tools/vfxcook/native/build.sh") || { echo "kiln-vfxcook did not build"; exit 1; }
# the cook's objects, with bindings.cpp built again under the sanitizers next to the test
objects=()
while IFS= read -r f; do objects+=("$f"); done < <(find "$KILN_OUT/vfxcook/CMakeFiles" -name '*.o' ! -name 'main.cpp.o' ! -name 'bindings.cpp.o' | LC_ALL=C sort)
build_test() {
  "${CXX:-c++}" -std=c++23 -O1 -g0 -Wall -Wextra -fsanitize=address,undefined -pthread -I"$root/native/third_party" \
    "$here/test_bindings.cpp" "$root/native/services/vfx/cook/bindings.cpp" "${objects[@]}" -o "$out/test_bindings"
}
step build build_test && step native "$out/test_bindings" "$here/fixtures" "$root"
step harness env KILN_VFXCOOK="$tool" python3 -I "$root/native/services/vfx/shaders/test/test_layouts.py" -v
step fingerprint python3 -I "$root/tools/vfxcook/tests/test_vfxcook.py" -v Fingerprint
if ((${#failed[@]})); then echo "bindings: FAILED: ${failed[*]}"; exit 1; fi
echo "bindings: all checks passed"
