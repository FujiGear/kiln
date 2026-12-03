// SPDX-License-Identifier: MIT
// keen::FactionType numbers kiln.combat compares (the shelter's and the villager guard's hit rules, the shelter's aggro
// scan and buff rule). Since 0.2.0-dev.32.14 they come by name from the build's reflection (kiln.types), read once by
// combat.cpp's on_ready before the game runs (game_factions(); reflected_hit.h read_factions), never compiled in: -1
// until read, or when the build lacks the name. A faction byte (0..255) never equals -1, so an unread number matches
// nothing. The shelter and the villager guard turn themselves off while one they need is missing (players_known(),
// hazards_known()), with the names.
#pragma once
#include <cstdint>
#include <string>

namespace kc {

struct Factions {
    // the players' side
    int32_t player = -1, automated_player = -1, player_ally = -1;
    // traps, hazards and the environment, not creatures (game data: spike, wall and pendulum traps, proximity mines and
    // fog barrels are HitAll, saw blades HitOthers, moving platforms and props Environment)
    int32_t environment = -1, hit_all = -1, hit_others = -1;

    bool players_known() const { return player >= 0 && automated_player >= 0 && player_ally >= 0; }
    bool hazards_known() const { return environment >= 0 && hit_all >= 0 && hit_others >= 0; }
    bool player_side(uint8_t f) const { return f == player || f == automated_player || f == player_ally; }
    bool hazard(uint8_t f) const { return f == environment || f == hit_all || f == hit_others; }
};

// The process's numbers: written once by combat.cpp's on_ready (before the game runs and before any hook reads them),
// read-only afterwards. Host tests set them as a build has them.
inline Factions& game_factions() {
    static Factions f;
    return f;
}

// The names the build lacks, for a reason ("" when every one is there); players_only: only the players' side.
inline std::string factions_missing(const Factions& f, bool players_only = false) {
    std::string m;
    const auto add = [&m](int32_t v, const char* n) {
        if (v < 0) m += (m.empty() ? "" : ", ") + std::string(n);
    };
    add(f.player, "Player"), add(f.automated_player, "AutomatedPlayer"), add(f.player_ally, "PlayerAlly");
    if (!players_only) add(f.environment, "Environment"), add(f.hit_all, "HitAll"), add(f.hit_others, "HitOthers");
    return m.empty() ? m : "keen::FactionType has no " + m + " on this build (kiln.types)";
}

}  // namespace kc
