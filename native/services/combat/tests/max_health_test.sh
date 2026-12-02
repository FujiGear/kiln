#!/usr/bin/env bash
# kiln.combat max health (since 0.2.0-dev.32.11): the resolution of the game's max-health modifier slot and the per-entity
# raise book, on the host (no game, no Wine).   native/services/combat/tests/max_health_test.sh
# Real-resource checks as run.sh: KILN_ATTR_RESOURCE (the raw keen::AttributeContainerResource), or KILN_GAME_DIR (a game or
# server folder, read only) with KILN_SERVER_EXE (a copy of its exe), extracted with tools/kfc.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../../.." && pwd)
: "${KILN_OUT:=/tmp/kiln-combat-tests}"
out=$KILN_OUT/combat-max-health
mkdir -p "$out"
if [[ -z ${KILN_ATTR_RESOURCE:-} && -n ${KILN_GAME_DIR:-} && -n ${KILN_SERVER_EXE:-} ]]; then
  guid=$(cd "$out" && KILN_OUT="$out" python3 "$repo/tools/kfc/kfc.py" --game "$KILN_GAME_DIR" --exe "$KILN_SERVER_EXE" \
         list --type keen::AttributeContainerResource | head -1 | cut -d' ' -f1)
  (cd "$out" && KILN_OUT="$out" python3 "$repo/tools/kfc/kfc.py" --game "$KILN_GAME_DIR" --exe "$KILN_SERVER_EXE" \
         get "$guid" keen::AttributeContainerResource -o "$out/attributes.bin" >/dev/null)
  export KILN_ATTR_RESOURCE=$out/attributes.bin
fi
g++ -std=c++20 -O1 -g -Wall -Wextra -fsanitize=address,undefined \
    -I"$here/../../../core/abi" "$here/max_health_test.cpp" -o "$out/max-health-test"
"$out/max-health-test"
