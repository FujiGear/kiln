// SPDX-License-Identifier: MIT
// kiln.progression inside kiln-players.dll (kiln_progression.h): what players.cpp calls.
#pragma once
#include "kiln_api.h"
#include "kiln_progression.h"
#include "services/kiln_players.h"

namespace kiln::progression {

// kiln_plugin_main: resolves the layout and publishes "kiln.progression" (unless nothing of it works on this build).
void main(const KilnApi* api, KilnOwner owner);
// on_ready: registers the program kiln_players_progression with kiln.world.
void ready();
// Every server-world Pre, after kiln.players' scan (tick thread).
void pre(uint64_t step);
// The server world's session ended (a hosted game went back to the menu): drop what belongs to it.
void session_end();
// Internal content post-write notification, tick thread: refresh only the resident balance pair and invalidate samples.
void progression_balance_changed();
// For the Gate's playerState binder (gate_players_live.cpp, lane G8): the table's get and nodes, and a request of the
// binder's own (its completion is not told to the Gate again; the callback is the binder's)
KilnResult get(KilnEntity e, KilnProgression* out);
KilnResult nodes(KilnEntity e, KilnSkillNodeState* out, uint32_t capacity, uint32_t* out_count);
KilnResult submit_gate(KilnOwner owner, const KilnProgressionRequest& rq, uint64_t* out_request);

}  // namespace kiln::progression

namespace kiln::players {
// A player in game with this entity (kiln.players' snapshot of this step). Any thread.
bool in_game(KilnEntity entity);
// kiln.players' record of a player entity / of a player slot (0..15) in this step's snapshot. Any thread.
bool get(KilnEntity entity, KilnPlayer* out);
bool by_slot(uint32_t slot, KilnPlayer* out);
}  // namespace kiln::players
