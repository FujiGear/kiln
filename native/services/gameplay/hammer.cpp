// SPDX-License-Identifier: MIT
// gate: binder gameplay (kiln.gameplay.hammer: the material PlaceBlueprint gives a placing player's shape, replaced in a register at its load; reads only the op's player and the item's material byte)
// kiln.gameplay.hammer v1 (abi/services/kiln_gameplay_hammer.h, since 0.2.0-dev.32.16): the table, the live facts and the
// link. The rules are hammer_core.cpp's (host-tested); this file gives them the game:
//  - the link: one kiln.hooks mid link at the sigdb point gameplay/PlaceBlueprintMaterial (sigdb/symbols/server.d/
//    gameplay-hammer.json), right after PlaceBlueprint loads the material item's voxel material into eax. rsi = the
//    building op (its player at op + gameplay/op.player), r14 = the material item's ItemInfo. The link replaces eax only
//    when the byte at r14 + gameplay/blueprint.material_id is what eax holds (so it is that load) and the player has a
//    material in the live server world. It goes in at the first set of the process, never at the start.
//  - the live server world's session: the server world's Pre (for the link) and kiln's session facts (for set), its
//    STOPPING (every entry goes), the owner-retiring observer (an owner's entries go);
//  - the row gameplay.hammer_material, reported whenever its answer changes.
#include <atomic>
#include <cstddef>
#include <cstring>

#include "hammer_core.h"
#include "internal.h"
#include "kiln_hook.hpp"
#include "services/kiln_caps.h"
#include "services/kiln_hooks.h"
#include "services/kiln_players.h"

namespace kg {
namespace {

constexpr const char* kRow = "gameplay.hammer_material";
constexpr const char* kFeature = "gameplay.blueprint_material";

uintptr_t g_site = 0;                  // gameplay/PlaceBlueprintMaterial
int64_t g_op_player = -1;              // gameplay/op.player
int64_t g_material_id = -1;            // gameplay/blueprint.material_id
std::atomic<uint32_t> g_live_world{0}; // the live server world's session (the server world's Pre), 0 = none
std::atomic<uint64_t> g_reported{0};   // hammer::generation() the row was last reported for
KilnHandle g_link = 0;
std::atomic<bool> g_players_watched{false};  // subscribed to kiln.players' joins and leaves

// At gameplay/PlaceBlueprintMaterial, on the worker thread that places the shape (under kiln.hooks' fault guard).
void KILN_CALL on_material(KilnRegisters* r, void*) {
    if (!hammer::any()) return;
    KilnEntity player = 0;
    std::memcpy(&player, reinterpret_cast<const void*>(r->rsi + static_cast<uintptr_t>(g_op_player)), sizeof player);
    const uint8_t loaded = *reinterpret_cast<const uint8_t*>(r->r14 + static_cast<uintptr_t>(g_material_id));
    if (loaded != static_cast<uint8_t>(r->rax)) return;  // not the load this link stands after: leave it
    uint8_t material = 0;
    if (hammer::substitute(g_live_world.load(std::memory_order_acquire), player, &material)) r->rax = material;
}

const KilnHooksApi* hooks_api() {
    const KilnHooksApi* h = kiln::hooks_v2(g_api);
    return h && h->header.size >= offsetof(KilnHooksApi, mid2_checked) + sizeof(void*) && h->mid2_checked ? h : nullptr;
}

// The lazy link's installer: the first set's thread, under hammer_core's mutex. A checked installation: refused, nothing
// written, when some thread could not be checked (Again), else in or failed for the process.
hammer::Install install_link(const char** why) {
    const KilnHooksApi* h = hooks_api();
    if (!h) {
        *why = "kiln.hooks has no checked mid installation";
        return hammer::Install::Failed;
    }
    const KilnHookOrder o = kiln::hook_detail::make_order(0, "kiln.gameplay.hammer/PlaceBlueprintMaterial", nullptr, nullptr);
    uint32_t unchecked = 0;
    const KilnResult rc = h->mid2_checked(g_owner, g_site, &o, &on_material, nullptr, &g_link, &unchecked);
    if (rc != KILN_OK && unchecked) {
        KG_W("kiln.gameplay.hammer: hooking the hammer's material (gameplay/PlaceBlueprintMaterial) was refused: %u "
             "thread(s) could not be checked; a later set tries again",
             static_cast<unsigned>(unchecked));
        *why = "hooking the hammer's material was refused on every attempt: threads that could not be checked "
               "(kiln-gameplay's log says which)";
        return hammer::Install::Again;
    }
    if (rc != KILN_OK) {
        KG_E("kiln.gameplay.hammer: hooking the hammer's material (gameplay/PlaceBlueprintMaterial) failed (%d); hammer "
             "materials stay off until the game restarts",
             rc);
        *why = "hooking the hammer's material failed at the first set (kiln-gameplay's log says why)";
        return hammer::Install::Failed;
    }
    KG_I("kiln.gameplay.hammer: hooked at the first set (+0x%llx)", static_cast<unsigned long long>(g_site - h->image_base()));
    return hammer::Install::Bound;
}

// The row, whenever hammer_core's answer changed since the last report.
void publish_row() {
    const uint64_t gen = hammer::generation();
    if (g_reported.exchange(gen, std::memory_order_acq_rel) == gen) return;
    const auto* caps = static_cast<const KilnCapsApi*>(g_api->service(kstr(KILN_CAPS_SERVICE), 1));
    if (!caps || !caps->report) return;
    const char* why = nullptr;
    bool installed = false;
    const bool ok = hammer::usable(&why, &installed);
    const char* text = !ok ? (why ? why : "")
                     : installed ? "the hammer's material is hooked"
                                 : "the hammer's material is ready on this build; it is hooked at the first set";
    const uint32_t reason = ok ? KILN_CAP_REASON_NONE
                          : hammer::install_failed() ? KILN_CAP_REASON_FAULTED
                                                     : KILN_CAP_REASON_SYMBOL_MISSING;
    caps->report(g_owner, kstr(kRow), ok ? KILN_CAP_AVAILABLE : KILN_CAP_UNAVAILABLE, reason, kstr(text));
}

uint32_t live_server_world() {
    KilnSessionInfo s{};
    s.size = sizeof s;
    if (g_api->session(&s) != KILN_OK) return 0;
    const bool authority = s.state == KILN_SESSION_DEDICATED || s.state == KILN_SESSION_HOST;
    return authority && s.worlds[KILN_WORLD_SERVER] ? s.sessions[KILN_WORLD_SERVER] : 0;
}

void KILN_CALL on_server_pre(const KilnTickInfo*, void*) { g_live_world.store(live_server_world(), std::memory_order_release); }

void KILN_CALL on_world(const KilnWorldEvent* ev, void*) {
    if (ev->kind != KILN_WORLD_SERVER || ev->event != KILN_WORLD_STOPPING) return;
    g_live_world.store(0, std::memory_order_release);
    hammer::world_stopped();
}

void KILN_CALL on_owner_retiring(KilnOwner owner, void*) { hammer::owner_gone(owner); }

void KILN_CALL on_player(const KilnPlayerEvent* ev, void*) {
    if (ev && ev->kind == KILN_PLAYER_LEFT) hammer::player_left(ev->player.entity);
}

// A player who leaves loses the material, for every caller (C mods too): a player's entity id is the game's slot + 1, so
// the next player in the slot would otherwise build in it. kiln-players may load after kiln-gameplay: subscribed at the
// first set that stores an entry (and again at a later set while kiln.players is not there).
void watch_players() {
    if (g_players_watched.load(std::memory_order_acquire)) return;
    const auto* players = static_cast<const KilnPlayersApi*>(g_api->service(kstr(KILN_PLAYERS_SERVICE), KILN_PLAYERS_VERSION));
    if (!players || players->header.size < offsetof(KilnPlayersApi, subscribe) + sizeof(void*) || !players->subscribe) return;
    if (g_players_watched.exchange(true, std::memory_order_acq_rel)) return;
    KilnHandle h = 0;
    if (players->subscribe(g_owner, &on_player, nullptr, &h) != KILN_OK) {
        g_players_watched.store(false, std::memory_order_release);
        KG_W("kiln.gameplay.hammer: kiln.players refused the leave subscription; a later set tries again");
    }
}

KilnResult KILN_CALL h_set(KilnOwner owner, KilnEntity player, uint32_t material) {
    const KilnResult rc = hammer::set({live_server_world()}, owner, player, material);
    if (rc == KILN_OK) watch_players();
    publish_row();
    return rc;
}
KilnResult KILN_CALL h_clear(KilnOwner owner, KilnEntity player) { return hammer::clear(owner, player); }
KilnResult KILN_CALL h_get(KilnEntity player, uint32_t* material, KilnOwner* owner) {
    return hammer::get(player, material, owner);
}
KilnResult KILN_CALL h_status(KilnGameplayHammerStatus* out) { return hammer::status(out); }

const KilnGameplayHammerApi kTable = {
    {sizeof(KilnGameplayHammerApi), KILN_GAMEPLAY_HAMMER_VERSION},
    &h_set,
    &h_clear,
    &h_get,
    &h_status,
};

}  // namespace

// From kiln_plugin_main: readies the lazy link (nothing is hooked here) or leaves it unbound with its reason, subscribes
// the facts, reports the row, and publishes the table. KILN_OK unless the table could not be registered.
KilnResult hammer_register(KilnOwner owner) {
    KilnStr name{kFeature, std::strlen(kFeature)};
    const bool resolved = g_api->feature(name) &&
                          g_api->symbol(kstr("gameplay/PlaceBlueprintMaterial"), &g_site) == KILN_OK && g_site &&
                          g_api->constant(kstr("gameplay/op.player"), &g_op_player) == KILN_OK &&
                          g_api->constant(kstr("gameplay/blueprint.material_id"), &g_material_id) == KILN_OK;
    const KilnHooksApi* h = hooks_api();
    KilnHandle sub = 0;
    if (!resolved) {
        hammer::unbound_reason(nullptr);  // the default reason: no verified site on this build
        KG_I("kiln.gameplay.hammer: unavailable: sigdb %s is not resolved on this game build", kFeature);
    } else if (g_op_player <= 0 || g_op_player >= 0x1000 || g_material_id <= 0 || g_material_id >= 0x10000) {
        hammer::unbound_reason("sigdb gameplay/op.player or gameplay/blueprint.material_id is out of range");
        KG_W("kiln.gameplay.hammer: not bound: op.player %lld, material_id %lld", static_cast<long long>(g_op_player),
             static_cast<long long>(g_material_id));
    } else if (!h || h->header.size < offsetof(KilnHooksApi, subscribe_owner_retiring) + sizeof(void*) ||
               !h->subscribe_owner_retiring || h->subscribe_owner_retiring(owner, &on_owner_retiring, nullptr, &sub) != KILN_OK) {
        hammer::unbound_reason("kiln.hooks has no checked mid installation or owner retirement notifications");
        KG_W("kiln.gameplay.hammer: not bound: kiln.hooks lacks checked mid links or owner retirement notifications");
    } else if (g_api->subscribe_world(owner, &on_world, nullptr, &sub) != KILN_OK ||
               g_api->subscribe_world_tick(owner, KILN_WORLD_SERVER, KILN_TICK_PRE, &on_server_pre, nullptr, &sub) != KILN_OK) {
        hammer::unbound_reason("kiln-gameplay could not follow the server world");
        KG_W("kiln.gameplay.hammer: not bound: no server world subscription");
    } else {
        hammer::set_installer(&install_link);
        KG_I("kiln.gameplay.hammer: ready on this build (+0x%llx); hooked at the first set",
             static_cast<unsigned long long>(g_site - h->image_base()));
    }
    publish_row();
    return g_api->register_service(owner, kstr(KILN_GAMEPLAY_HAMMER_SERVICE), &kTable);
}

}  // namespace kg
