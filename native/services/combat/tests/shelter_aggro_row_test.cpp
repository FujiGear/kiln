// SPDX-License-Identifier: MIT
// combat.shelter's row follows kiln.world's ai.target binder (game update 27054986): while the binder refuses (no layout
// for this build, its writes not ready) the row and the status say "aggro: false" with the binder's reason, a changed
// reason is re-reported, and "aggro: true" only once the binder can apply. The real shelter.cpp over fakes of kiln.caps,
// kiln.world, kiln.types (server 27054986's reflection), kiln.npcai and kiln.internal.world.aitarget.
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <vector>

#include "../combat_internal.h"
#include "../shelter_core.h"
#include "services/kiln_caps.h"
#include "services/kiln_combat_shelter.h"
#include "services/kiln_npcai.h"
#include "services/kiln_types.h"
#include "services/kiln_world.h"
#include "../../world/kiln_world_aitarget_internal.h"
#include "../../world/tests/ai_target_builds.h"

namespace kc {
HitOffsets H;  // the captured hit fields shelter.cpp's drops_hit reads (combat.cpp's resolve() sets them)
void* component(uintptr_t, uint32_t, uint32_t, uint64_t*) { return nullptr; }  // no creature: the scan finds none
bool read_u8(const void*, uint8_t*) { std::abort(); }
bool read_u32(const void*, uint32_t*) { std::abort(); }
bool copy_bytes(void*, const void*, size_t) { std::abort(); }
namespace shelter {
void boot(const KilnApi*, KilnOwner, bool);
void on_ready();
void pre(uintptr_t world);
}  // namespace shelter
}  // namespace kc

namespace {
int passed = 0, failed = 0;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    ok ? ++passed : ++failed;
}
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

std::vector<std::string> g_rows;  // combat.shelter's reports, in order
std::string g_binder_why;         // what the fake binder's ready says ("" ready)
const KilnCombatShelterApi* g_shelter = nullptr;
aibuilds::Build g_types_build = aibuilds::new_build();

KilnCapsApi g_caps{};
KilnWorldApi g_world{};
KilnNpcAiApi g_npcai{};
KilnWorldAiTargetInternalApi g_target{};

const void* KILN_CALL service(KilnStr name, uint32_t) {
    const std::string_view n(name.ptr, name.len);
    if (n == KILN_CAPS_SERVICE) return &g_caps;
    if (n == KILN_WORLD_SERVICE) return &g_world;
    if (n == KILN_TYPES_SERVICE) return aibuilds::serve(g_types_build);
    if (n == KILN_NPCAI_SERVICE) return &g_npcai;
    if (n == KILN_WORLD_AITARGET_INTERNAL_SERVICE) return &g_target;
    return nullptr;
}

// One scan period of Pre runs (the shelter decides aggro at the first Pre of each period)
void scan_period() {
    for (uint64_t i = 0; i < kc::shelter::kScanEvery; ++i) kc::shelter::pre(0x1000);
}
KilnShelterStatus status() {
    KilnShelterStatus s{};
    s.size = sizeof s;
    g_shelter->status(&s);
    return s;
}
}  // namespace

int main() {
    g_caps.header = {sizeof(KilnCapsApi), 1};
    g_caps.report = [](KilnOwner, KilnStr row, uint32_t, uint32_t, KilnStr detail) -> KilnResult {
        if (std::string_view(row.ptr, row.len) == "combat.shelter") g_rows.emplace_back(detail.ptr, detail.len);
        return KILN_OK;
    };
    g_world.header = {sizeof(KilnWorldApi), 1};
    g_world.find = [](uint32_t, KilnEntity*, uint32_t, uint32_t* n) -> KilnResult {
        *n = 0;
        return KILN_OK;
    };
    g_world.exists = [](KilnEntity) { return false; };
    g_npcai.header = {sizeof(KilnNpcAiApi), KILN_NPCAI_VERSION};
    g_npcai.status = [](KilnNpcAiStatus* s) -> KilnResult {
        s->reserved = 0;
        return KILN_OK;
    };
    g_target.header = {sizeof(KilnWorldAiTargetInternalApi), KILN_WORLD_AITARGET_INTERNAL_VERSION};
    g_target.ready = [](char* why, size_t cap) -> KilnResult {
        std::snprintf(why, cap, "%s", g_binder_why.c_str());
        return g_binder_why.empty() ? KILN_OK : KILN_ERR_UNAVAILABLE;
    };
    g_target.forget = [](KilnOwner, KilnEntity, const KilnAiTargetSheltered*, uint32_t, KilnStr, KilnAiTargetForgetFn,
                         void*) -> KilnResult { return KILN_OK; };
    g_target.forget_release = [](KilnOwner, const uint64_t*, uint32_t) -> KilnResult { return KILN_OK; };
    KilnApi api{};
    api.service = &service;
    api.feature = [](KilnStr) { return false; };
    api.log = [](KilnOwner, int32_t, KilnStr line) { std::printf("  log: %.*s\n", static_cast<int>(line.len), line.ptr); };
    api.register_service = [](KilnOwner, KilnStr name, const void* table) -> KilnResult {
        if (std::string_view(name.ptr, name.len) == KILN_COMBAT_SHELTER_SERVICE)
            g_shelter = static_cast<const KilnCombatShelterApi*>(table);
        return KILN_OK;
    };
    // keen::FactionType as all 7 builds reflect it (combat.cpp reads it by name before the shelter's Ready)
    kc::Factions& f = kc::game_factions();
    f.player = 7, f.automated_player = 8, f.player_ally = 11, f.environment = 0, f.hit_all = 1, f.hit_others = 9;
    kc::shelter::boot(&api, 1, true);
    kc::shelter::on_ready();

    // 1. the binder refuses for want of this build's layout: aggro false with its reason, in the row and the status
    const std::string layout = "gate:unmapped: ai.target: no layout for this build: kiln.types is not loaded";
    g_binder_why = layout;
    scan_period();
    const std::string want = "aggro: false (kiln.world's ai.target binder cannot clear an enemy's aggro: " + layout + ")";
    check(!g_rows.empty() && has(g_rows.back(), want), "the row says aggro: false with the binder's layout reason (" +
                                                           (g_rows.empty() ? std::string() : g_rows.back()) + ")");
    KilnShelterStatus s = status();
    check(s.aggro == 0 && has(s.detail, "no layout for this build"), "the status: aggro 0, the reason in its detail");
    const size_t rows = g_rows.size();
    scan_period();
    check(g_rows.size() == rows, "the same reason is not reported again");

    // 2. the reason changes while aggro stays off: the row follows (never a stale reason)
    g_binder_why = "gate:unmapped: ai.target: both SelectedTargets and DynamicAggro must be READY for tracked writes";
    scan_period();
    check(g_rows.size() == rows + 1 && has(g_rows.back(), "must be READY for tracked writes") && !has(g_rows.back(), "no layout"),
          "a changed reason while aggro stays off is re-reported (" + g_rows.back() + ")");

    // 3. the binder can apply: aggro true
    g_binder_why.clear();
    scan_period();
    check(has(g_rows.back(), "aggro: true") && status().aggro == 1, "the binder ready: aggro: true");

    // 4. it refuses again: aggro false with the reason (no aggro: true while refused)
    g_binder_why = layout;
    scan_period();
    check(has(g_rows.back(), want) && status().aggro == 0, "refused again: aggro: false with the reason");

    std::printf("shelter_aggro_row_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
