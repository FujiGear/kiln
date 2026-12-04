#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# host10s: the content sync's native export at many mods' size (times printed, -O2 as a release build, no sanitizers) and its
# export revision (the checks). sync_export_cost_test.cpp says what it covers.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:?set KILN_OUT to the build directory}"
out=$KILN_OUT/content-tests
mkdir -p "$out"
. "$here/regmap_fixture.sh"
regmap=$(regmap_fixture "$out")
echo "== sync-export-cost-test (host, -O2)"
flags=(-std=c++20 -O2 -DNDEBUG -Wall -Wextra -Wno-unused-function -Wno-missing-field-initializers -D__fastcall= -ffunction-sections -fdata-sections
       -I"$here/host" -I"$here/../../../core/abi" -I"$here/../../../third_party")
# as registry_sync_test.sh: registry_live_test supplies an in-memory section reader; this copy of packs.cpp contributes only export_changes_json
g++ "${flags[@]}" -DKILN_CONTENT_GAMEDATA -Dregistry_sections=sync_pack_registry_sections -Dregistry_schema=sync_pack_registry_schema \
    -c "$here/../packs.cpp" -o "$out/sync-export-cost-packs.o"
g++ "${flags[@]}" -DKILN_REGISTRY_SYNC_GAMEDATA -DKILN_REGMAP_DIR="\"$regmap\"" \
    "$here/sync_export_cost_test.cpp" "$here/registry_sync_gamedata.cpp" "$here/../refl.cpp" "$here/../gear.cpp" "$here/../registry/ir.cpp" "$here/../registry/compose.cpp" "$here/../registry/saves.cpp" \
    "$here/../registry/formulas.cpp" "$here/../registry/regmap.cpp" "$here/../registry/report.cpp" "$out/sync-export-cost-packs.o" "$here/../pack_lowering.cpp" \
    -Wl,--gc-sections -o "$out/sync-export-cost-test"
"$out/sync-export-cost-test"
