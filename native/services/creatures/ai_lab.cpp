// SPDX-License-Identifier: MIT
// gate: exempt lab tier (the readiness switch: on only with kiln/data/kiln.creatures/force-ready, a lab server's file; never in a player's game)
// kiln.creatures: the lab readiness switch (split out of ai.cpp in 0.2.0-dev.32 round 3, the Gate). A lab test forces a creature's
// actor "ready" bit so a playerless lab can drive it; set_ready refuses (UNAVAILABLE) without the switch file, so nothing here
// runs in a player's game or on a player's server (DESIGN 8.0 "lab tier", owner ruling 11-26 on lab tools).
#include <filesystem>
#include <unordered_map>
#include <vector>

#include "internal.h"

namespace kcr {
namespace {

std::unordered_map<KilnEntity, std::vector<KilnOwner>> g_forced;
int g_lab_switch = -1;  // -1 unknown

std::string data_file(const char* name) {
    char buf[1024];
    size_t n = 0;
    if (g_api->path(KILN_PATH_DATA, buf, sizeof buf, &n) != KILN_OK) return {};
    return std::string(buf, n) + "\\kiln.creatures\\" + name;
}

bool file_exists(const std::string& p) {
    if (p.empty()) return false;
    // p is UTF-8: std::fopen would read it in the ANSI code page
    std::error_code ec;
    return std::filesystem::is_regular_file(std::filesystem::path(std::u8string(p.begin(), p.end())), ec);
}

}  // namespace

bool lab_ready_switch() {
    if (g_lab_switch < 0) g_lab_switch = file_exists(data_file("force-ready")) ? 1 : 0;
    return g_lab_switch == 1;
}

// ai.cpp's Pre, first: the forced creatures' ready bit
void ai_lab_pre() {
    if (g_forced.empty() || !F.ready) return;
    for (auto it = g_forced.begin(); it != g_forced.end();) {
        uint32_t n = 0;
        auto* a = static_cast<uint8_t*>(component(it->first, H::Actor, &n));
        if (!a) {
            it = g_forced.erase(it);
            continue;
        }
        uint64_t st = 0;
        if (static_cast<uint32_t>(L.actor_state) + 8 <= n && seh_read(a + L.actor_state, &st, 8)) {
            st |= 1ull << L.ready_bit;
            seh_write(a + L.actor_state, &st, 8);
        }
        ++it;
    }
}

KilnResult ai_set_ready(KilnOwner owner, KilnEntity e, uint32_t mode) {
    if (!F.ready) return KILN_ERR_UNAVAILABLE;
    if (!lab_ready_switch()) return KILN_ERR_UNAVAILABLE;
    if (mode > KILN_CREATURE_READY_FORCE) return KILN_ERR_INVALID_ARGUMENT;
    if (!component(e, H::Actor)) return entity_exists(e) ? KILN_ERR_UNAVAILABLE : KILN_ERR_NOT_FOUND;
    auto& owners = g_forced[e];
    std::erase(owners, owner);
    if (mode == KILN_CREATURE_READY_FORCE) owners.push_back(owner);
    if (owners.empty()) g_forced.erase(e);
    return KILN_OK;
}

void ai_release_owner(KilnOwner owner) {
    for (auto it = g_forced.begin(); it != g_forced.end();) {
        std::erase(it->second, owner);
        it = it->second.empty() ? g_forced.erase(it) : std::next(it);
    }
}

bool ai_forced(KilnEntity e) { return g_forced.count(e) != 0; }

}  // namespace kcr
