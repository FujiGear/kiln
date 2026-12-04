// SPDX-License-Identifier: MIT
// kiln.players' gameplay flag (since 0.2.0-dev.32.17), the part without the game (tests/gameplay_flags_test.cpp).
//
// The game's PlayerInput.fromClientIsReadyForGameplay says that a player's game finished loading and plays. kiln.players
// reads it for each in-game player of the records source in the server world's Pre (playerstate.cpp, the game's
// reflection by name) and puts it into KilnPlayer.flags; the capability row players.gameplay says whether this build can.
#pragma once
#include <cstdint>
#include <string>

#include "services/kiln_caps.h"
#include "services/kiln_players.h"

namespace kiln::players {

// `flags` with the gameplay bits of one scan: `read` is playerstate's answer (1 ready, 0 not yet, -1 not read). Only an
// in-game player of the game's records gets them (a log-only entry's entity is a guess); any old bits are cleared.
inline uint32_t with_gameplay(uint32_t flags, uint32_t state, int read) {
    flags &= ~static_cast<uint32_t>(KILN_PLAYER_HAS_GAMEPLAY | KILN_PLAYER_IN_GAMEPLAY);
    if (state != KILN_PLAYER_IN_GAME || !(flags & KILN_PLAYER_FROM_RECORDS) || read < 0) return flags;
    return flags | KILN_PLAYER_HAS_GAMEPLAY | (read > 0 ? static_cast<uint32_t>(KILN_PLAYER_IN_GAMEPLAY) : 0u);
}

// The row players.gameplay.
struct GameplayRow {
    uint32_t state = KILN_CAP_PENDING;
    uint32_t reason = KILN_CAP_REASON_SESSION;
    std::string text;
};

constexpr const char* kGameplayRow = "players.gameplay";

// reflection: the sigdb feature players.reflection is on; records: the player records resolved (sigdb) and, once a server
// world ran (validated), were found consistent; field: -1 not asked yet (no validated scan), 0 the build's reflection has
// no such field (why), 1 it has.
inline GameplayRow gameplay_row(bool reflection, bool records, bool validated, int field, const std::string& why) {
    GameplayRow r;
    if (!reflection) {
        r.state = KILN_CAP_UNAVAILABLE;
        r.reason = KILN_CAP_REASON_SYMBOL_MISSING;
        r.text = "players.reflection is off on this build: the game's PlayerInput cannot be read by name";
    } else if (!records) {
        r.state = KILN_CAP_UNAVAILABLE;
        r.reason = validated ? KILN_CAP_REASON_FAULTED : KILN_CAP_REASON_SYMBOL_MISSING;
        r.text = validated ? "the game's player records failed their checks in this world (kiln.log): player entities are not known"
                           : "the game's player records are not resolved on this build: player entities are not known";
    } else if (field < 0) {
        r.text = "waits for the first server-world step (the game's reflection is read then)";
    } else if (field == 0) {
        r.state = KILN_CAP_UNAVAILABLE;
        r.reason = KILN_CAP_REASON_SYMBOL_MISSING;
        r.text = why.empty() ? "the game's gameplay flag is not on this build" : why;
    } else {
        r.state = KILN_CAP_AVAILABLE;
        r.reason = KILN_CAP_REASON_NONE;
        r.text = "the game's PlayerInput.fromClientIsReadyForGameplay of each player in game (server world, every step)";
    }
    return r;
}

}  // namespace kiln::players
