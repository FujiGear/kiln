#!/usr/bin/env bash
# Native state, hook lifecycle and concurrent readers without a game or Wine.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${KILN_OUT:=/tmp/kiln-npcai-tests}"
mkdir -p "$KILN_OUT/npcai-tests"
g++ -std=c++20 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined \
    -I"$here/stubs" -I"$here/../../../core/abi" "$here/npcai_test.cpp" -o "$KILN_OUT/npcai-tests/npcai-test"
"$KILN_OUT/npcai-tests/npcai-test"
# villager combat bodies (since 0.2.0-dev.31.33): civilian villagers with a combat body are no one's hostile target
g++ -std=c++20 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined \
    -I"$here/stubs" -I"$here/../../../core/abi" "$here/shield_test.cpp" -o "$KILN_OUT/npcai-tests/shield-test"
"$KILN_OUT/npcai-tests/shield-test"
# sheltered players (dev.32 next patch, kiln.combat.shelter): a player kiln.combat shelters is no enemy's hostile target
g++ -std=c++20 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined \
    -I"$here/stubs" -I"$here/../../../core/abi" "$here/shelter_test.cpp" -o "$KILN_OUT/npcai-tests/shelter-test"
"$KILN_OUT/npcai-tests/shelter-test"
