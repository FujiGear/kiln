#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Renders the Kiln mod manager to PNGs without the game (tools/ui-preview/README.md).
#   tools/ui-preview/preview.sh [--font TTF] [--no-game-font] [--scene NAME] [--size WxH --scale S]
#                               [--language TAG --locales DIR]  (Kiln's texts in that language, e.g. zh-CN with a stub
#                               translation in DIR; the game's own fonts are read with game_fonts.py, outside the
#                               tree: the default group's (Cyrillic, Thai) and a Chinese, Japanese or Korean group's)
#   tools/ui-preview/preview.sh --plates [--plate ID] [--no-game] [--report-only] [--require OWNER]
#                               the visual gate (README.md "Plates"): one scene per plate of the approved design, drawn
#                               with kiln.ui.theme / kiln.ui.widgets over the render harness's game data (or its
#                               placeholders), scored against the plates by compare.py: $KILN_OUT/preview/plates/report.md
#                               (--require C2: a region plates.json gives to C2 that the scene leaves not implemented fails)
#   --glyphs keyboard|xbox|playstation|switch   the input the widgets see (default: keyboard and mouse; with --plates, each
#                               plate's plates.json "input", e.g. plate 12 is drawn with an Xbox pad)
#   --build-only                build the shim and the preview app (a missing symbol stops the link with its name), no render
#   tools/ui-preview/preview.sh --shell-scene NAME|all [--no-game] [--size WxH]
#                               a scene of the redesign's Kiln shell that is no plate (Kiln.Ui.Preview/ShellScenes.cs: a
#                               mod's own menu sections, ...), drawn like the plates and not scored: $KILN_OUT/preview/shell/
# (--no-game-font also leaves the game's colours out: the game look is then its neutral stand-in)
# Output: $KILN_OUT/preview/*.png (KILN_OUT default: <repo>/.out). Builds the shim and the preview app first; one run at a
# time per KILN_OUT (a second one waits).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../.." && pwd)
: "${KILN_OUT:=$repo/.out}"
export LP_NUM_THREADS=${LP_NUM_THREADS:-4}  # a software renderer's threads (Mesa's llvmpipe), 4 unless set: a shared PC
out=$KILN_OUT/preview
mkdir -p "$out" "$KILN_OUT/ui-preview"
if command -v flock >/dev/null; then  # the objects, the app and the plates' outputs are shared by runs on this KILN_OUT
  exec 9>>"$KILN_OUT/ui-preview/.lock"
  flock -n 9 || { echo "preview: another preview run uses $KILN_OUT; waiting for it" >&2; flock 9; }
fi
font="" scene="" size="" scale=1 gamefont=1 checkz=0 checktext=0 language="" locales="" plates=0 plate="" reportonly=0 require=() glyphs="" buildonly=0
shellscene=
while (($#)); do
  case $1 in
    --font) font=$2; shift 2 ;;
    --no-game-font) gamefont=0; shift ;;
    --scene) scene=$2; shift 2 ;;
    --size) size=$2; shift 2 ;;
    --scale) scale=$2; shift 2 ;;
    --check-z) checkz=1; shift ;;
    --check-text) checktext=1; shift ;;
    --language) language=$2; shift 2 ;;
    --locales) locales=$2; shift 2 ;;
    --plates) plates=1; shift ;;
    --plate) plates=1; plate=$2; shift 2 ;;
    --no-game) gamefont=0; shift ;;
    --report-only) reportonly=1; shift ;;
    --require) require+=(--require "$2"); shift 2 ;;
    --glyphs) glyphs=$2; shift 2
      [[ $glyphs =~ ^(keyboard|xbox|playstation|switch)$ ]] || { echo "--glyphs: keyboard, xbox, playstation or switch" >&2; exit 2; } ;;
    --build-only) buildonly=1; shift ;;
    --shell-scene) shellscene=$2; shift 2 ;;
    *) echo "unknown argument $1" >&2; exit 2 ;;
  esac
done
userfont=$font
if [[ -n $size ]]; then sizes=("$size $scale"); else sizes=("1920x1080 1" "2560x1440 1" "1920x1080 1.5" "3440x1440 1" "1920x1200 1"); fi

# the shim: Dear ImGui + kiln.ui's drawing slots and looks (the game's code) + the rasteriser
imgui=$repo/native/third_party/imgui
b=$KILN_OUT/ui-preview
for f in imgui imgui_draw imgui_tables imgui_widgets; do
  [[ $b/$f.o -nt $imgui/$f.cpp ]] || g++ -std=c++20 -O2 -fPIC -w -I"$imgui" -c "$imgui/$f.cpp" -o "$b/$f.o" &
done
wait
for f in bc7decomp rgbcx; do  # kiln.assets' texture decoding (the render harness's fake_game.h), for the theme's art
  [[ $b/$f.o -nt $repo/native/third_party/bc7enc/$f.cpp ]] || g++ -std=c++20 -O2 -fPIC -w -c "$repo/native/third_party/bc7enc/$f.cpp" -o "$b/$f.o" &
done
wait
harness=$repo/native/services/ui/tests/render_harness
inc=(-I"$repo/native/services/ui/tests/stubs" -I"$repo/native/services/ui" -I"$repo/native/core/abi" -I"$imgui" -I"$repo/native/third_party"
     -I"$repo/native/services" -I"$harness")
pids=()
g++ -std=c++20 -O2 -fPIC -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -c "$here/shim.cpp" "${inc[@]}" -o "$b/shim.o" & pids+=($!)
g++ -std=c++20 -O2 -fPIC -w -c "$here/theme_shim.cpp" "${inc[@]}" -o "$b/theme_shim.o" & pids+=($!)
# kiln.ui's own code, by rule (no list to keep up to date):
# - drawn, linked whole: the looks and fonts (style), kiln.ui.theme (theme, game_art, ui_scale, render's styled text) and
#   the widget set (every widgets*.cpp; none yet is fine, the scenes say "not implemented"). One that does not build stops
#   the preview.
# - every other native/services/ui/*.cpp that builds without the game goes into an archive the linker takes a file from
#   only when the drawn code calls into it; one that does not build here (Win32, Vulkan, hooks: input.cpp, ui.cpp, vk.cpp)
#   is left out, and shim.cpp / theme_shim.cpp stand in for what the drawn code needs from it (the KilnUiApi table, the
#   widgets' input snapshot).
# The link takes -Wl,--no-undefined: a symbol nothing defines stops it with the symbol's name, never a widget that draws
# nothing or a crash on the first call.
ui=$repo/native/services/ui
drawn=(style theme game_art ui_scale render)
for f in "$ui"/widgets*.cpp; do [[ -f $f ]] && drawn+=("$(basename "$f" .cpp)"); done
for f in "${drawn[@]}"; do
  g++ -std=c++20 -O2 -fPIC -w -c "$ui/$f.cpp" "${inc[@]}" -o "$b/ui-$f.o" & pids+=($!)
done
failed=0
for p in "${pids[@]}"; do wait "$p" || failed=1; done
((failed == 0)) || { echo "preview: the shim did not build (above)" >&2; exit 1; }
rm -f "$b/style.o" "$b"/extra-*.o "$b"/extra-*.log "$b/libkiln_ui_extra.a"
extra=() left=()
for f in "$ui"/*.cpp; do
  n=$(basename "$f" .cpp)
  [[ " ${drawn[*]} " == *" $n "* ]] || extra+=("$n")
done
for n in "${extra[@]}"; do
  while (($(jobs -rp | wc -l) >= 6)); do wait -n || true; done
  { g++ -std=c++20 -O2 -fPIC -w -c "$ui/$n.cpp" "${inc[@]}" -o "$b/extra-$n.o" 2>"$b/extra-$n.log" || rm -f "$b/extra-$n.o"; } &
done
wait
for n in "${extra[@]}"; do [[ -f $b/extra-$n.o ]] || left+=("$n"); done
built=("$b"/extra-*.o)
[[ -e ${built[0]} ]] && ar rcs "$b/libkiln_ui_extra.a" "${built[@]}"
objs=()
for f in "${drawn[@]}"; do objs+=("$b/ui-$f.o"); done
[[ -f $b/libkiln_ui_extra.a ]] && objs+=("$b/libkiln_ui_extra.a")
if ! g++ -shared -pthread -Wl,--no-undefined "$b/shim.o" "$b/theme_shim.o" "$b/bc7decomp.o" "$b/rgbcx.o" "$b"/imgui*.o "${objs[@]}" \
    -lz -o "$b/libkiln_ui_preview.so"; then
  echo "preview: the shim did not link: kiln.ui's drawn code needs the symbols above, which nothing in the preview defines." >&2
  echo "  Left out (they do not build without the game; their errors: $b/extra-<name>.log): ${left[*]:-none}" >&2
  echo "  Give the preview its own stand-in for them in tools/ui-preview/theme_shim.cpp (as for input.cpp's widgets input)." >&2
  exit 1
fi
# theme_shim.cpp asks for kui::widgets_table() weakly (null = no widget set): when the tree has widgets*.cpp, one of them
# must define it, or every widget region would quietly read "not implemented"
# (nm's whole output read first: grep -q would close the pipe early and pipefail would read nm's SIGPIPE as "absent")
syms=$(nm -D --defined-only "$b/libkiln_ui_preview.so")
if ((${#drawn[@]} > 5)) && [[ $'\n'$syms$'\n' != *" _ZN3kui13widgets_tableEv"$'\n'* ]]; then
  echo "preview: the tree has ${drawn[*]:5} but none defines kui::widgets_table() (kiln.ui.widgets would read as absent)" >&2
  exit 1
fi

pgame=$gamefont
if ((plates)) || [[ -n $shellscene ]]; then gamefont=0; fi  # the plates take the theme's game data instead (below)
# the game's UI font, read from the local game at run time (never copied into the tree)
if [[ -z $font && $gamefont == 1 ]]; then
  font=$(python3 -I "$here/game_font.py" "$KILN_OUT/ui-preview/game-ui-font.ttf" 2>/dev/null || true)
  [[ -n $font ]] || echo "game font not found: the preview uses a system font" >&2
fi
# the game's UI colours (its UI bundle and the layout of the fields kiln.ui reads), the same way; else the neutral stand-in
colors=()
if [[ $gamefont == 1 ]]; then
  mapfile -t colors < <(python3 -I "$here/game_colors.py" "$KILN_OUT/ui-preview/game-ui-bundle" 2>/dev/null || true)
  ((${#colors[@]} == 2)) || { colors=(); echo "game colours not found: the game look is its neutral stand-in" >&2; }
fi

# the game's font resource and the files kiln.ui reads from it, as in game: the default group's (its Latin source and bold,
# Cyrillic, Thai) for every language, and a Chinese, Japanese or Korean language's own group
fontres=()
case ${language,,} in
  zh-tw|zh-hk|zh-mo|zh-hant*) lid=21 ;;
  zh*) lid=20 ;;
  ja*) lid=11 ;;
  ko*) lid=13 ;;
  *) lid=0 ;;
esac
if [[ $gamefont == 1 && ( -z $userfont || $lid != 0 ) ]]; then
  res=$(python3 -I "$here/game_fonts.py" "$KILN_OUT/ui-preview/game-fonts" --language "$lid" 2>/dev/null || true)
  if [[ -n $res ]]; then fontres=(--font-resource "$res" --font-blobs "$KILN_OUT/ui-preview/game-fonts"); font=""
  else echo "the game's fonts were not found: a CJK or Cyrillic language's texts stay English in the preview" >&2; fi
fi

gamefont=$pgame
# a failed build stops here: the previous build's app (and Kiln.Ui) must never draw this tree's plates. No shared build
# servers (they run outside the caller's slot and priority, and would hold the run lock: 9>&-), at most 4 nodes.
blog=$KILN_OUT/ui-preview/dotnet-build.log
if ! dotnet build "$here/Kiln.Ui.Preview/Kiln.Ui.Preview.csproj" --artifacts-path "$KILN_OUT/dotnet" -v q -nologo \
    -m:4 -p:UseSharedCompilation=false --disable-build-servers >"$blog" 2>&1 9>&-; then
  grep -E "error" "$blog" | sort -u >&2 || cat "$blog" >&2
  echo "preview: the preview app did not build (log: $blog)" >&2
  exit 1
fi
warnings=$({ grep -E ": warning " "$blog" || true; } | sort -u | wc -l)  # (no match: grep's 1 would end the script)
((warnings == 0)) || echo "preview: the preview app built with $warnings warnings (log: $blog)" >&2
app=$KILN_OUT/dotnet/bin/Kiln.Ui.Preview/debug/Kiln.Ui.Preview.dll
if ((buildonly)); then echo "preview: built $b/libkiln_ui_preview.so and $app"; exit 0; fi
input=()
[[ -n $glyphs ]] && input=(--glyphs "$glyphs")

# the theme's game data as the render harness reads it (game_ui_data.py, outside the tree), else its placeholders: data=()
theme_data() {
  data=()
  if ((gamefont)) && [[ -f $harness/game_ui_data.py ]]; then
    python3 -c 'import ctypes, sys; sys.exit(ctypes.CDLL(sys.argv[1]).kiln_preview_theme_paths(sys.argv[2].encode()))' \
      "$b/libkiln_ui_preview.so" "$b/theme-paths.txt"
    if dir=$(python3 -I "$harness/game_ui_data.py" "$KILN_OUT/ui-preview/game" "$b/theme-paths.txt" 2>/dev/null) && [[ -n $dir ]]; then
      data=(--theme-data "$dir")
    fi
  fi
  ((${#data[@]})) || echo "plates: the game's UI data is not read here (no game, or --no-game): the render harness's placeholders" >&2
  return 0
}

if [[ -n $shellscene ]]; then
  theme_data
  sout=$out/shell
  mkdir -p "$sout"
  exec dotnet "$app" --shim "$b/libkiln_ui_preview.so" --out "$sout" --size "${size:-1920x1080}" --shell-scenes "$shellscene" \
    "${data[@]}" "${input[@]}" 9>&-
fi

if ((plates)); then
  pout=$out/plates
  mkdir -p "$pout"
  theme_data
  # one run per plate size (the shim's window has one size per process)
  sel=()
  [[ -n $plate ]] && sel=(--only "$plate")
  mapfile -t psizes < <(python3 -I "$here/compare.py" --plates "$here/plates.json" --sizes "${sel[@]}")
  ((${#psizes[@]})) || { echo "plates: no plate $plate in plates.json (or plates.json is not valid)" >&2; exit 2; }
  # this run's id goes into every status.json: a picture an earlier run left (a scene that crashed this time) fails
  run="$(date +%s%N)-$$"
  for s in "${psizes[@]}"; do
    args=(--shim "$b/libkiln_ui_preview.so" --out "$pout" --size "$s" --plates "$here/plates.json" --run-id "$run" "${data[@]}" "${input[@]}")
    [[ -n $plate ]] && args+=(--scene "$plate")
    dotnet "$app" "${args[@]}" 9>&- || echo "plates: the $s run ended with $? (its plates count as not rendered)" >&2
  done
  cmp=(python3 -I "$here/compare.py" --plates "$here/plates.json" --renders "$pout" --run-id "$run")
  cmp+=("${sel[@]}" "${require[@]}")
  ((reportonly)) && cmp+=(--report-only)
  exec "${cmp[@]}"
fi
if ((checkz)); then exec dotnet "$app" --shim "$b/libkiln_ui_preview.so" --out "$out" --size 1920x1080 --check-z; fi
if ((checktext)); then exec dotnet "$app" --shim "$b/libkiln_ui_preview.so" --out "$out" --size 1920x1080 --check-text; fi
for s in "${sizes[@]}"; do
  read -r size scale <<<"$s"
  args=(--shim "$b/libkiln_ui_preview.so" --out "$out" --size "$size" --scale "$scale")
  [[ -n $font ]] && args+=(--font "$font")
  bold=${font%.ttf}-bold.ttf  # game_font.py writes the game's bold face next to the regular one
  [[ -n $font && -f $bold ]] && args+=(--bold-font "$bold")
  ((${#colors[@]} == 2)) && args+=(--game-colors "${colors[0]}" --game-layout "${colors[1]}")
  [[ -n $scene ]] && args+=(--scene "$scene")
  [[ -n $language ]] && args+=(--language "$language")
  [[ -n $locales ]] && args+=(--locales "$locales")
  ((${#input[@]})) && args+=("${input[@]}")
  ((${#fontres[@]})) && args+=("${fontres[@]}")
  dotnet "$app" "${args[@]}"
done
