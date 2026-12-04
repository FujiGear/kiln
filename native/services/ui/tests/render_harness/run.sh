#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# kiln.ui's offline render harness (README.md): builds it, reads the local game's UI data when it is installed (outside the
# tree), runs its check, and renders the scenes into PNGs.
#   run.sh [--check] [--no-game] [--scene NAME] [--size WxH ...] [--out DIR] [other harness arguments]
# Output: $KILN_OUT/ui-harness/*.png (KILN_OUT default: <repo>/native/build). Needs g++ (zlib optional); python3 for the game data.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
native=$(cd "$here/../../../.." && pwd)
: "${KILN_OUT:=$native/build}"
export KILN_OUT
b=$KILN_OUT/ui-harness/build
out=$KILN_OUT/ui-harness
mkdir -p "$b"
check=0 game=1 args=()
while (($#)); do
  case $1 in
    --check) check=1; shift ;;
    --no-game) game=0; shift ;;
    --out) out=$2; shift 2 ;;
    *) args+=("$1"); shift ;;
  esac
done
imgui=$native/third_party/imgui
cxx=(g++ -std=c++20 -O1 -g -pthread)
for f in imgui imgui_draw imgui_tables imgui_widgets; do
  [[ $b/$f.o -nt $imgui/$f.cpp ]] || "${cxx[@]}" -w -I"$imgui" -c "$imgui/$f.cpp" -o "$b/$f.o" &
done
for f in bc7decomp rgbcx; do
  [[ $b/$f.o -nt $native/third_party/bc7enc/$f.cpp ]] || "${cxx[@]}" -O2 -w -c "$native/third_party/bc7enc/$f.cpp" -o "$b/$f.o" &
done
wait
inc=(-I"$native/services/ui/tests/stubs" -I"$native/services/ui" -I"$native/core/abi" -I"$imgui" -I"$native/third_party"
     -I"$native/services" -I"$here" -I"$imgui/vulkan-headers/include")
warn=(-Wall -Wextra -Wno-unused-parameter -Wno-unused-function)
# kiln.ui's own code under test: the looks and fonts, the theme, kiln.ui.chrome, the game's art, the scale, kiln.render's
# styled text, kiln.ui.widgets (the controls, the lists)
for f in style theme window_skin game_art ui_scale render widgets_core widgets_list; do
  "${cxx[@]}" "${warn[@]}" "${inc[@]}" -c "$native/services/ui/$f.cpp" -o "$b/$f.o" &
done
wait
# zlib compresses the PNGs when its header is there; without it they are written uncompressed (still valid)
z=()
if echo '#include <zlib.h>' | "${cxx[@]}" -E -x c++ - >/dev/null 2>&1; then z=(-DKILN_HARNESS_ZLIB); fi
"${cxx[@]}" "${warn[@]}" "${inc[@]}" "${z[@]}" "$here/harness.cpp" "$b"/*.o ${z:+-lz} -o "$b/ui-render-harness"
data=()
if ((game)); then
  "$b/ui-render-harness" --paths > "$b/paths.txt"
  if dir=$(python3 -I "$here/game_ui_data.py" "$KILN_OUT/ui-harness/game" "$b/paths.txt" 2>/dev/null) && [[ -n $dir ]]; then
    data=(--game-data "$dir")
  else
    echo "the game is not installed here (or tools/kfc cannot read it): the harness uses its placeholders" >&2
  fi
fi
if ((check)); then
  exec "$b/ui-render-harness" --check --quiet "${data[@]}" "${args[@]}"
fi
mkdir -p "$out"
exec "$b/ui-render-harness" --quiet --out "$out" "${data[@]}" "${args[@]}"
