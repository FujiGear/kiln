#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# unlock-pricing (0.2.0-dev.32.11): shadow.cpp's real cost hooks and cost_unlock over a fake game (the game's IsUnlocked,
# NodeSet, Reachable and PointsSpent as host functions behind a fake kiln.hooks): Kiln's own unlock pays and records what
# the game's own unlock does under PlayerRules.SkillCost. No game, no Windows (SEH not modelled), ASan/UBSan.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:?set KILN_OUT}/skills-host-test
mkdir -p "$out"
g++ -std=c++20 -O1 -g -pthread -Wall -Wextra -Werror -Wno-unused-function -Wno-unused-parameter -Wno-missing-field-initializers \
  -fsanitize=address,undefined -fno-sanitize-recover=undefined \
  '-D__try=try' '-D__except(x)=catch(...)' \
  -I"$here/.." -I"$here/../../content/tests/host" -I"$here/../../../core/abi" -I"$here/../../../third_party" \
  "$here/test_unlock_cost.cpp" -o "$out/test_unlock_cost"
"$out/test_unlock_cost"
