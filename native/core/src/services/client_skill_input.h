// SPDX-License-Identifier: MIT
// kiln.client.skill_input: submit / status / cancel and the producer behind them (abi/services/kiln_client_skill_input.h
// says what; docs/kiln/services/skills.md "From the local player's client"; the game side: docs/re/abilities.md "The
// client side of a skill request"). Pure: no game, no Windows; the service (client_skill_input_service.cpp) gives it the
// game through Game and the live facts through Env. Host test: native/core/tests/test-client-skill-input.sh.
//
// The game's own path (client 26430625 / 27054636 / 27063612, static): a skill screen posts UnlockSkillEvent (skill 0 =
// reset all) or UnlearnSkillEvent into the client world; the client frame's input action writer, after the step's input
// message, writes the local player's event into ClientPlayerInput.data.unlockSkillAction: version (the client world's
// step counter), skillId, unlearnSkill, resetAllSkills. The next messages carry the record; the server's player_skilltree
// runs it once when the version differs from ServerConsumedPlayerInput.consumedUnlockSkillAction, and stores that version
// whether the action succeeded or not. The server picks one queued input per step (the newest older one when it is
// behind), so a version the client replaces before any message with it was applied is never run.
//
// So the producer, at kiln.client's observation (the writer filled the step's record; the step's message copies it next):
//  - writes only while the gameplay gate is open and the record's action is settled: unchanged since the previous
//    safe visit, and a fresh hosted consumed-version sample: the action is either 0 or exactly that consumed version. Observation counts
//    and unrelated skill-data changes cannot prove consumption; joined nonzero actions are never overwritten;
//  - writes skillId, unlearnSkill and resetAllSkills, then version = the visit's step - 1: the step the action writer
//    of the frame before would have stamped and did not, never stamped again (its next stamp is this step's), above every
//    version the record held, so neither the player's next action nor the server's consumed version can equal it;
//  - then watches: the hosted world's consumed version reaching it (CONSUMED), the local player's replicated
//    PlayerSkillsUi changing (APPLIED), kHoldSteps visits unchanged (DELIVERED), or the record's version replaced
//    (SUPERSEDED). It never writes a request twice.
//
// Threads. submit/status/cancel: any thread, the slot's mutex for a copy only. observe: the client's main thread inside
// the observation; it only try-locks the slot (a visit a caller holds the lock for is skipped and counted) and calls only
// the Game it is given. publish_consumed: the server world's thread (atomics only).
#pragma once
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>

#include "services/kiln_client_skill_input.h"
#include "services/kiln_types.h"

namespace kiln::skill_input {

constexpr uint32_t kHoldSteps = KILN_SKILL_INPUT_HOLD_STEPS;
constexpr uint32_t kHostMaxSteps = 10 * KILN_SKILL_INPUT_HOLD_STEPS;  // a host's sent request without its consumed version
constexpr uint64_t kQueueMs = KILN_SKILL_INPUT_QUEUE_MS;
constexpr uint64_t kConsumedFreshMs = 2000;  // a hosted consumed version older than this is not used

// sigdb client.skill_input_sites' captures on this build (the game's own stores of the action, client_skill_input.json)
// and the observation's version getter: offsets in ClientPlayerInput, the stamp's call target and client/WorldStepOf.
struct Sites {
    uint32_t skill = 0, unlearn = 0, reset = 0, version = 0;
    uintptr_t stamp = 0, step_of = 0;
};

// What the producer writes and reads on this build. The record's four offsets and the hosted server world's consumed
// version (keen::ecs::ServerConsumedPlayerInput.consumedUnlockSkillAction.version) are required. Replicated skill data
// (keen::ecs::PlayerSkillsUi) is an optional hint only, never permission to overwrite an action.
struct Layout {
    uint32_t record = 0;  // keen::ecs::ClientPlayerInput's size
    uint32_t skill = 0, unlearn = 0, reset = 0, version = 0;
    uint32_t consumed_hash = 0, consumed_size = 0, consumed_at = 0;
    uint32_t skills_hash = 0, skills_size = 0;
    uint32_t actor_hash = 0, actor_size = 0, actor_state = 0, teleport_hash = 0;
    uint64_t blocked_states = 0, ready_state = 0;
    uint8_t hud_in_game = 0;
};
constexpr uint32_t kMaxSkills = 512;  // PlayerSkillsUi is 136 bytes on all three builds; a bigger one turns APPLIED off

// The layout from the build's reflection (kiln.types, by name), checked against sigdb's captures: nullptr when the
// producer can write, else the reason (*l untouched). The optional parts are filled when they resolve, else left 0 with
// their reason in *consumed_why / *skills_why (empty when resolved).
const char* resolve(const KilnTypesApi* types, const Sites& sites, Layout* l, std::string* consumed_why,
                    std::string* skills_why);

// The game's memory, under a guard: false when a copy faulted or the component is missing.
struct Game {
    bool (*read)(void* ctx, void* dst, uintptr_t src, size_t n);
    bool (*write)(void* ctx, uintptr_t dst, const void* src, size_t n);
    // The local player's replicated keen::ecs::PlayerSkillsUi in the client world (n = Layout::skills_size bytes).
    bool (*skills)(void* ctx, uintptr_t world, KilnEntity entity, void* dst, size_t n);
    void* ctx;
    // Required before a queued action is written: live world, gameplay HUD, living/ready player, no teleport.
    bool (*ready)(void* ctx, uintptr_t world, KilnEntity entity);
};

// One visit of the observation to the local player's ClientPlayerInput.
struct Observation {
    uintptr_t record;   // the component's address
    uintptr_t world;    // the client world
    KilnEntity entity;  // the local player's entity
    uint32_t session;   // the client session
    uint32_t step;      // the client world's step counter (the version the game stamps its actions with this step)
    bool hosted = false;  // session kind, never inferred from whether a consumed sample happens to be fresh
};

// The live facts the members check.
struct Env {
    bool client_side;       // the game client
    bool hooks;             // not safe idle
    bool owner_alive;       // the calling owner is not revoked
    uint32_t live_session;  // the live client world's session, 0 = none
    bool (*owner_alive_now)(KilnOwner);  // asked again once a request is in the slot (nullptr: never)
    bool remote = false;  // joined sessions have no proven acknowledgement path yet
};

KilnResult submit(const Env& env, KilnOwner owner, uint64_t expected_session, const KilnSkillInputRequest* request,
                  uint32_t* request_id);
KilnResult status(const Env& env, KilnOwner owner, uint32_t request_id, KilnSkillInputStatus* out);
KilnResult cancel(const Env& env, KilnOwner owner, uint32_t request_id, uint32_t* cancelled);

// The producer's binding (as building input's): the layout, or nullptr (an open request ends cancelled either way).
void bind(const Layout* layout);
bool bound(const char** why);
void unbound_reason(const char* why);  // a static string; nullptr: the default (no proven path on this build)

// The lazy install: the first submit that passes its own checks calls it once (under its own mutex), as building input.
enum class Install { Bound, Again, Failed };
constexpr uint32_t kInstallAttempts = 3;
using Installer = Install (*)(Layout* layout, const char** why);
void set_installer(Installer install);  // nullptr: none; clears install_failed()
bool install_failed();
bool usable(const char** why, bool* installed);
uint64_t generation();  // grows at every change of usable()'s answer (kiln.caps)
void remote_session(bool remote);  // the live session: joined requests stay off until an acknowledgement path is proven
bool remote_session();

// The producer: one visit (client main thread).
void observe(const Observation& o, const Game& g);

// The hosted server world's consumed version of the local player (its thread, at each server step while wanted() is
// true): `entity`'s ServerConsumedPlayerInput.consumedUnlockSkillAction.version.
bool wanted(KilnEntity* entity);  // a request is open and the producer can use the consumed version; the entity to read
void publish_consumed(KilnEntity entity, uint32_t version, uint32_t client_session);
void consumed_gone();  // the server world stopped (or no longer has the component): nothing fresh to use

// The client world's STOPPING (its thread): a request of that session or older ends cancelled.
void session_ended(uint32_t session);
// A revoked owner: its queued request is cancelled; a sent one runs to its end.
void owner_gone(KilnOwner owner);

// The newest request, whoever its owner (the service's kiln.log lines, on the client's Pre): its id (0: none yet) and state.
uint32_t peek(KilnSkillInputStatus* out);

struct Stats {
    uint64_t skipped;   // visits skipped because a caller held the slot
    uint64_t faults;    // guarded copies that faulted (the request ended cancelled)
    uint64_t installs;  // installer calls that returned
    uint64_t written;   // requests written into the input
};
Stats stats();

// Host tests.
void set_clock_for_tests(uint64_t (*ms)());  // nullptr: the steady clock
void reset_for_tests();
std::mutex& mutex_for_tests();

}  // namespace kiln::skill_input
