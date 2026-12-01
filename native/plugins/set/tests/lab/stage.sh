#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# stage.sh <lab game dir> <kiln-set-labprobe.dll> [--settest]: puts kiln-set's combat_xp lab check into a LAB server
# (docs/kiln/set.md "Lab tests"), with Kiln (kiln-set.dll included) already deployed there and the lab stopped:
#   kiln/plugins/kiln-set-labprobe.dll        the native half (xp_probe.cpp; native/build.sh kiln-set-labprobe builds
#                                             it into $KILN_OUT/cmake/bin/tests/set-lab/)
#   kiln/control/set-labprobe.lab             its marker: without it the probe does nothing
#   shrouded_engine_tweaks/mods/setxplab/     the Lua half (setxplab/init.lua)
#   shrouded_engine_tweaks/mods/settest/      with --settest: the wider SET API conformance mod (mods/tests/set-test)
# Then start the lab, wait for "setxplab done:" in kiln/logs/kiln.log, stop it and run check.py on that log.
# Never into a player's install or the live server: the marker turns on a plugin that calls game code.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
usage="usage: stage.sh <lab game dir> <kiln-set-labprobe.dll> [--settest]"
lab=${1:?$usage}
dll=${2:?$usage}
[[ -f $lab/enshrouded_server.exe || -f $lab/enshrouded.exe ]] || { echo "no game in $lab" >&2; exit 2; }
[[ -f $lab/kiln/plugins/kiln-set.dll ]] || { echo "no kiln/plugins/kiln-set.dll in $lab: deploy Kiln first" >&2; exit 2; }
[[ -f $dll ]] || { echo "no $dll" >&2; exit 2; }
# The probe scans for the catalog's own pattern: refuse a probe whose copy differs from contracts.cpp's.
python3 -I - "$here/../../src/contracts.cpp" "$here/xp_probe.cpp" <<'EOF'
import re, sys
def literal(path, decl):
    m = re.search(decl + r'\s*=\s*((?:\s*"[^"]*")+)\s*;', open(path, encoding="utf-8").read())
    return " ".join("".join(re.findall(r'"([^"]*)"', m.group(1))).split()) if m else None
a = literal(sys.argv[1], r"static const char\* xp")
b = literal(sys.argv[2], r"constexpr char kPattern\[\]")
if not a or a != b:
    sys.exit(f"xp_probe.cpp's pattern is not contracts.cpp's combat_xp pattern:\n  {b}\n  {a}")
EOF
install -m 644 "$dll" "$lab/kiln/plugins/kiln-set-labprobe.dll"
mkdir -p "$lab/kiln/control"
: > "$lab/kiln/control/set-labprobe.lab"
mods=$lab/shrouded_engine_tweaks/mods
mkdir -p "$mods"
rm -rf "$mods/setxplab"
cp -r "$here/setxplab" "$mods/setxplab"
if [[ ${3:-} == --settest ]]; then
  rm -rf "$mods/settest"
  cp -r "$(git -C "$here" rev-parse --show-toplevel)/mods/tests/set-test/mods/settest" "$mods/settest"
fi
echo "staged: kiln-set-labprobe.dll + marker, setxplab$([[ ${3:-} == --settest ]] && echo ", settest") in $lab"
