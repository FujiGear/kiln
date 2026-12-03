// SPDX-License-Identifier: MIT
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

#include "../combat_internal.h"
#include "../factions.h"
#include "services/kiln_caps.h"
#include "services/kiln_combat_shelter.h"

namespace kc {
HitOffsets H;  // the captured hit fields shelter.cpp's drops_hit reads (combat.cpp's resolve() sets them)
void* component(uintptr_t, uint32_t, uint32_t, uint64_t*) { std::abort(); }
bool read_u8(const void*, uint8_t*) { std::abort(); }
bool read_u32(const void*, uint32_t*) { std::abort(); }
bool copy_bytes(void*, const void*, size_t) { std::abort(); }
namespace shelter {
void boot(const KilnApi*, KilnOwner, bool);
void on_ready();
}
}

// argv[1] "no-factions" (since 0.2.0-dev.32.14): Ready on a build whose reflection lacks a keen::FactionType name the
// rules compare (combat.cpp read none): the shelter turns off at Ready with the names in its row and status, and refuses
// holds. Otherwise the factions are as all 7 builds have them and the row ends on kiln.world's reason.
static std::string g_last;
static const KilnCombatShelterApi* g_table = nullptr;

int main(int argc, char** argv) {
    const bool no_factions = argc > 1 && std::strcmp(argv[1], "no-factions") == 0;
    if (!no_factions) {
        kc::Factions& f = kc::game_factions();
        f.player = 7, f.automated_player = 8, f.player_ally = 11, f.environment = 0, f.hit_all = 1, f.hit_others = 9;
    }
    static KilnCapsApi caps{};
    caps.report = [](KilnOwner, KilnStr, uint32_t, uint32_t, KilnStr detail) -> KilnResult {
        g_last.assign(detail.ptr, detail.len);
        return KILN_OK;
    };
    KilnApi api{};
    api.service = [](KilnStr name, uint32_t) -> const void* {
        return std::string_view(name.ptr, name.len) == KILN_CAPS_SERVICE ? &caps : nullptr;
    };
    api.feature = [](KilnStr) { return false; };
    api.log = [](KilnOwner, int32_t, KilnStr) {};
    api.register_service = [](KilnOwner, KilnStr name, const void* table) -> KilnResult {
        if (std::string_view(name.ptr, name.len) == KILN_COMBAT_SHELTER_SERVICE) g_table = static_cast<const KilnCombatShelterApi*>(table);
        return KILN_OK;
    };
    kc::shelter::boot(&api, 1, true);
    kc::shelter::on_ready();
    if (!no_factions) return g_last.find("kiln.world is not here") != std::string::npos ? 0 : 1;
    // the row: off, with the names (kiln.world's later report keeps them); the status: no hits, the same detail; a hold:
    // refused before anything else is asked
    const std::string want = "the shelter is off: keen::FactionType has no Player, AutomatedPlayer, PlayerAlly, Environment, "
                             "HitAll, HitOthers on this build (kiln.types)";
    if (g_last != want) return 2;
    KilnShelterStatus st{};
    st.size = sizeof st;
    if (!g_table || g_table->status(&st) != KILN_OK || st.hits != 0 || std::string_view(st.detail) != want) return 3;
    uint64_t hold = 0;
    if (g_table->hold(1, 1, &hold) != KILN_ERR_UNAVAILABLE || hold != 0) return 4;
    return 0;
}
