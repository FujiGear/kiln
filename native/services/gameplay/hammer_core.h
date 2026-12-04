// SPDX-License-Identifier: MIT
// kiln.gameplay.hammer's rules (abi/services/kiln_gameplay_hammer.h, docs/kiln/services/gameplay-hammer.md): the
// per-player table, the members' checks and refusals, the lazy installer's state, and the link's lookup. No game in
// here: hammer.cpp gives it the game (the server world's session, the mid link at gameplay/PlaceBlueprintMaterial, the
// service table and the row). Host tests: tests/hammer_test.cpp (tests/run.sh).
//
// The table: KILN_GAMEPLAY_HAMMER_MAX_PLAYERS words, each one atomic 64-bit word { player (32) | world session (24) |
// material (8) } (0 = free), so the link reads a whole entry or none and never a torn one. Members change it under one
// mutex, which also keeps each entry's owner. substitute() (the link, on the game's worker threads) reads atomics only:
// it takes no lock and allocates nothing.
#pragma once
#include <cstddef>
#include <cstdint>

#include "kiln_api.h"
#include "services/kiln_gameplay_hammer.h"

namespace kg::hammer {

// The process facts set() checks, from the live state (hammer.cpp).
struct Env {
    uint32_t live_world;  // the live server world's session in this process, 0 = none (a joined client, a menu)
};

KilnResult set(const Env& env, KilnOwner owner, KilnEntity player, uint32_t material);
KilnResult clear(KilnOwner owner, KilnEntity player);
KilnResult get(KilnEntity player, uint32_t* out_material, KilnOwner* out_owner);
KilnResult status(KilnGameplayHammerStatus* out);

// The link: `player` places a shape in server world `world`. True with *out when a mod set that player a material in
// that world (counted as applied). An entry of another world never applies.
bool substitute(uint32_t world, KilnEntity player, uint8_t* out);
// Whether any entry exists (the link's first test: nothing else is read while none does).
bool any();

// The server world stopped: every entry goes (one server world runs at a time, so all are of it or older).
void world_stopped();
// A player left (kiln.players' LEFT): that player's entry goes, whoever set it. A player's entity id is the game's
// slot + 1, so the next player in that slot would otherwise build in the material.
void player_left(KilnEntity player);
// A revoked owner: its entries go, and set() answers it KILN_ERR_REVOKED from now on (the last kRetiredKept owners).
void owner_gone(KilnOwner owner);
constexpr uint32_t kRetiredKept = 256;

// The lazy link, as kiln.client.build_cursor's: hammer.cpp gives an installer once the build's sigdb holds and installs
// nothing; the first set() that passes its own checks calls it, once at a time, on the calling thread. Install::Again
// (kiln.hooks could not check every thread and wrote nothing) answers that set KILN_ERR_UNAVAILABLE and lets a later set
// try again, at least kInstallRetryNs later and up to kInstallAttempts in all. Anything else, or the last attempt, is
// final for the process: install_failed() turns true and its reason (a static string) becomes usable()'s answer.
enum class Install { Bound, Again, Failed };
constexpr uint32_t kInstallAttempts = 3;
constexpr int64_t kInstallRetryNs = 1'000'000'000;
using Installer = Install (*)(const char** why);
void set_installer(Installer install);  // nullptr: none (the default)
// The reason usable() gives while there is neither an installer nor a link (a static string; nullptr: the default).
void unbound_reason(const char* why);
// Whether set can succeed on this build: the link is in, or an installer waits for the first set. *why says why not;
// *installed: the link is in.
bool usable(const char** why, bool* installed);
bool install_failed();
// Grows at every change of usable()'s answer (the row follows it).
uint64_t generation();

// Host tests.
void set_clock_for_tests(int64_t (*ns)());  // nullptr: the steady clock
void reset_for_tests();                     // empty table, unbound (default reason), no installer, zero counters

}  // namespace kg::hammer
