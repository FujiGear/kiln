// SPDX-License-Identifier: MIT
// Production v30 character-name adapter with an appended kiln.players service function, no engine.
#include "emf_internal.h"
#include <cstdio>
#include <string>

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)
namespace kemf {
const KilnApi* g_api = nullptr;
uint32_t g_side = KILN_SIDE_SERVER;
Services S;
static Mod mod;
Mod* caller_mod(const void*) { return &mod; }
void unsupported(const Mod*, const char*, const char*) {}
void refuse(const Mod*, const char*, const char*, bool) {}
void note_call(const char*) {}
void fill_terrain(EmfApi*) {}
}
using namespace kemf;
static bool tick = true;
static int reads = 0;
static KilnResult result = KILN_OK;
static KilnResult KILN_CALL name(KilnEntity entity, char* buf, uint32_t cap, uint32_t* length) {
    ++reads;
    CHECK(entity == 2 && cap >= 2);
    if (result != KILN_OK && result != KILN_ERR_BUFFER_TOO_SMALL) return result;
    const std::string text = "Runa";
    *length = 4;
    auto n = std::min<size_t>(text.size(), cap - 1);
    std::memcpy(buf, text.data(), n); buf[n] = 0;
    return n < text.size() ? KILN_ERR_BUFFER_TOO_SMALL : result;
}
int main() {
    KilnApi api{};
    api.world = [](uint32_t kind) { return kind == KILN_WORLD_SERVER ? uintptr_t{0x1000} : uintptr_t{0x2000}; };
    api.on_world_thread = [](uint32_t kind) { return tick && kind == KILN_WORLD_SERVER; };
    g_api = &api;
    KilnPlayersApi players{};
    players.header = {sizeof players, KILN_PLAYERS_VERSION};
    players.character_name = &name;
    S.players = &players;
    EmfApi table{};
    fill_v40(&table);
    auto* world = reinterpret_cast<EmfWorld*>(uintptr_t{0x1000});
    char buf[8] = "dirty";
    CHECK(table.player_character_name(world, 2, buf, sizeof buf) && std::string(buf) == "Runa");
    CHECK(table.player_character_name(world, 2, buf, 3) && std::string(buf) == "Ru");
    const int before = reads;
    for (auto* w : {static_cast<EmfWorld*>(nullptr), reinterpret_cast<EmfWorld*>(uintptr_t{0x2000})})
        CHECK(!table.player_character_name(w, 2, buf, sizeof buf) && !buf[0]);
    tick = false;
    CHECK(!table.player_character_name(world, 2, buf, sizeof buf) && !buf[0]);
    tick = true;
    CHECK(!table.player_character_name(world, 0, buf, sizeof buf) && !buf[0]);
    CHECK(!table.player_character_name(world, 2, nullptr, 8));
    CHECK(!table.player_character_name(world, 2, buf, 1) && !buf[0]);
    CHECK(reads == before);
    for (auto rc : {KILN_ERR_NOT_FOUND, KILN_ERR_UNAVAILABLE}) {
        result = rc;
        std::strcpy(buf, "dirty");
        CHECK(!table.player_character_name(world, 2, buf, sizeof buf) && !buf[0]);
    }
    result = KILN_OK;
    players.header.size = offsetof(KilnPlayersApi, character_name);
    CHECK(!table.player_character_name(world, 2, buf, sizeof buf));
    S.players = nullptr;
    CHECK(!table.player_character_name(world, 2, buf, sizeof buf));
    std::printf("character_name_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
