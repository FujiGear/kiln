// SPDX-License-Identifier: MIT
// Production v43 permissions glue against kiln.players, with no game or engine reads.
#include "emf_internal.h"

#include <cstdio>
#include <set>
#include <string>

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)

namespace kemf {
const KilnApi* g_api = nullptr;
uint32_t g_side = KILN_SIDE_SERVER;
Services S;
static Mod mod;
static unsigned unsupported_calls = 0;
static std::set<std::string> unsupported_fns;
Mod* caller_mod(const void*) { return &mod; }
void unsupported(const Mod*, const char* fn, const char*) { ++unsupported_calls; unsupported_fns.insert(fn); }
void refuse(const Mod*, const char*, const char*, bool) {}
static unsigned noted = 0;
void note_call(const char* fn) { noted += std::string(fn) == "player_permissions"; }
void fill_terrain(EmfApi*) {}
EmfWorld* world_of_kind(uint32_t kind) {
    return kind == KILN_WORLD_SERVER ? reinterpret_cast<EmfWorld*>(uintptr_t{0x1000}) : nullptr;
}
static bool on_thread = true;
bool on_thread_of(EmfWorld* w) { return on_thread && w == world_of_kind(KILN_WORLD_SERVER); }
}  // namespace kemf
using namespace kemf;

static KilnPlayer player{};
static KilnResult get_result = KILN_OK;
static unsigned get_calls = 0;
static KilnResult KILN_CALL get_player(KilnEntity entity, KilnPlayer* out) {
    ++get_calls;
    CHECK(entity == 7 && out && out->size == sizeof *out);
    if (get_result != KILN_OK) return get_result;
    *out = player;
    return KILN_OK;
}

int main() {
    KilnApi api{};
    api.world = [](uint32_t kind) { return reinterpret_cast<uintptr_t>(world_of_kind(kind)); };
    api.on_world_thread = [](uint32_t kind) { return kind == KILN_WORLD_SERVER && on_thread; };
    g_api = &api;
    EmfApi t{};
    fill_v40(&t);
    CHECK(t.player_permissions);
    auto* w = world_of_kind(KILN_WORLD_SERVER);
    uint32_t perms = UINT32_MAX;
    // Unavailable/old tables and missing members fail closed; only the existing once-per-mod logger is used.
    CHECK(!t.player_permissions(w, 7, &perms) && perms == 0);
    CHECK(unsupported_fns.count("player_permissions") == 1);
    KilnPlayersApi players{};
    players.header = {sizeof players, KILN_PLAYERS_VERSION};
    S.players = &players;
    CHECK(!t.player_permissions(w, 7, &perms) && perms == 0);
    players.get = &get_player;
    players.header.size = offsetof(KilnPlayersApi, get);
    CHECK(!t.player_permissions(w, 7, &perms) && perms == 0 && get_calls == 0);
    players.header.size = sizeof players;
    player.size = sizeof player;
    player.entity = 7;
    player.state = KILN_PLAYER_IN_GAME;
    player.flags = KILN_PLAYER_HAS_PERMISSIONS | KILN_PLAYER_FROM_RECORDS;
    // EMF exposes precisely these six rights, not arbitrary future Kiln flags or EMF's chat-admin list. Without a
    // known admin bit (no KILN_PLAYER_HAS_ADMIN), is_admin is not read and the record's CanKickBan decides.
    for (uint32_t mask = 0; mask < 64; ++mask) {
        player.permissions = mask | 0x80000000u;
        player.is_admin = (mask & 1u) ? 0 : 1;  // disagrees with the permission bit, but is not known
        perms = UINT32_MAX;
        CHECK(t.player_permissions(w, 7, &perms) && perms == mask);
    }
    // EMF_PERM_KICK_BAN is "the game's admin" (EMF and the game's IsAdmin read the BasicPlayerInfos admin bit): when
    // kiln.players knows that bit it decides KICK_BAN both ways; the other five rights stay the record's.
    player.flags |= KILN_PLAYER_HAS_ADMIN;
    for (uint32_t mask = 0; mask < 64; ++mask) {
        player.permissions = mask;
        player.is_admin = (mask & 1u) ? 0 : 1;
        perms = UINT32_MAX;
        CHECK(t.player_permissions(w, 7, &perms) && perms == ((mask & ~EMF_PERM_KICK_BAN) | (player.is_admin ? EMF_PERM_KICK_BAN : 0u)));
    }
    // An admin the game stops treating as one (the bit cleared by a later scan) loses KICK_BAN at that scan, even
    // while the record's group still says CanKickBan.
    player.permissions = 0x3Fu;
    player.is_admin = 1;
    CHECK(t.player_permissions(w, 7, &perms) && perms == 0x3Fu);
    player.is_admin = 0;
    CHECK(t.player_permissions(w, 7, &perms) && perms == 0x3Eu);
    player.flags &= ~uint32_t{KILN_PLAYER_HAS_ADMIN};
    // A subsequent scan's changed group is read on every call; permissionless is a supported zero, not failure.
    player.permissions = KILN_PLAYER_CAN_EDIT_BASE;
    CHECK(t.player_permissions(w, 7, &perms) && perms == EMF_PERM_EDIT_BASE);
    player.permissions = 0;
    CHECK(t.player_permissions(w, 7, &perms) && perms == 0);
    const unsigned before = get_calls, logged = unsupported_calls;
    auto no_read = [&](EmfWorld* world, uint32_t entity) {
        perms = UINT32_MAX;
        CHECK(!t.player_permissions(world, entity, &perms) && perms == 0 && get_calls == before);
    };
    no_read(nullptr, 7);
    no_read(reinterpret_cast<EmfWorld*>(uintptr_t{0x2000}), 7);  // client/foreign/stale world
    no_read(w, 0);
    on_thread = false;
    no_read(w, 7);
    on_thread = true;
    CHECK(!t.player_permissions(w, 7, nullptr) && get_calls == before && unsupported_calls == logged);
    for (uint32_t state : {KILN_PLAYER_JOINING, KILN_PLAYER_LEAVING}) {
        player.state = state;
        perms = UINT32_MAX;
        CHECK(!t.player_permissions(w, 7, &perms) && perms == 0);
    }
    player.state = KILN_PLAYER_IN_GAME;
    get_result = KILN_ERR_NOT_FOUND;  // no player has it: EMF's plain false, not an unsupported report
    perms = UINT32_MAX;
    CHECK(!t.player_permissions(w, 7, &perms) && perms == 0 && unsupported_calls == logged);
    get_result = KILN_ERR_UNAVAILABLE;
    perms = UINT32_MAX;
    CHECK(!t.player_permissions(w, 7, &perms) && perms == 0 && unsupported_calls > logged);
    get_result = KILN_OK;
    player.flags = KILN_PLAYER_HAS_ADMIN | KILN_PLAYER_FROM_LOG;  // no known rights: never infer admin/all rights
    player.is_admin = 1;
    player.permissions = UINT32_MAX;
    perms = UINT32_MAX;
    CHECK(!t.player_permissions(w, 7, &perms) && perms == 0);
    // Known log fallback permissions are usable; no direct game memory is consulted. The known admin bit (1 here)
    // still decides KICK_BAN.
    player.flags |= KILN_PLAYER_HAS_PERMISSIONS;
    player.permissions = KILN_PLAYER_CAN_RECEIVE_EXP;
    CHECK(t.player_permissions(w, 7, &perms) && perms == (EMF_PERM_RECEIVE_EXP | EMF_PERM_KICK_BAN));
    player.is_admin = 0;
    CHECK(t.player_permissions(w, 7, &perms) && perms == EMF_PERM_RECEIVE_EXP);
    // state/emf.json "calls" counts what reached kiln.players: the three tables above that could not answer and every
    // get. Calls refused for their world, thread, entity 0 or a null output are not counted.
    CHECK(noted == get_calls + 3);
    std::printf("permissions_test (production v43, kiln.players): %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
