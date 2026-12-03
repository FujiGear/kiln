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
void note_call(const char*) {}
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
    // EMF exposes precisely these six rights, not arbitrary future Kiln flags or EMF's chat-admin list.
    for (uint32_t mask = 0; mask < 64; ++mask) {
        player.permissions = mask | 0x80000000u;
        player.is_admin = (mask & 1u) ? 0 : 1;  // deliberately disagree with the permission bit
        perms = UINT32_MAX;
        CHECK(t.player_permissions(w, 7, &perms) && perms == mask);
    }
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
    get_result = KILN_ERR_NOT_FOUND;
    perms = UINT32_MAX;
    CHECK(!t.player_permissions(w, 7, &perms) && perms == 0);
    get_result = KILN_ERR_UNAVAILABLE;
    perms = UINT32_MAX;
    CHECK(!t.player_permissions(w, 7, &perms) && perms == 0 && unsupported_calls > logged);
    get_result = KILN_OK;
    player.flags = KILN_PLAYER_HAS_ADMIN | KILN_PLAYER_FROM_LOG;  // no known rights: never infer admin/all rights
    player.is_admin = 1;
    player.permissions = UINT32_MAX;
    perms = UINT32_MAX;
    CHECK(!t.player_permissions(w, 7, &perms) && perms == 0);
    // Known log fallback permissions are usable; no direct game memory is consulted.
    player.flags |= KILN_PLAYER_HAS_PERMISSIONS;
    player.permissions = KILN_PLAYER_CAN_RECEIVE_EXP;
    CHECK(t.player_permissions(w, 7, &perms) && perms == EMF_PERM_RECEIVE_EXP);
    std::printf("permissions_test (production v43, kiln.players): %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
