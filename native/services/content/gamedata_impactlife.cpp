// SPDX-License-Identifier: MIT
// gate: binder assets (kiln#116, from 31.33: Kiln's own copies of four impact templates with a LifeTime, served as asset overrides through kiln.assets like the boot patches' layers; its one cast is kiln.json's path text)
// kiln.content gamedata: the stamina-damage impact templates' LifeTime (since 0.2.0-dev.31.33, kiln#116, found by
// Fuzen777; the bytes: impactlife.h). On by default; kiln.json "impacts": {"staminaLifeTime": false} switches it off.
//
// When the game's resource service is up and nothing has read through it (kiln.assets when_resources_ready, the moment
// resource patches use), each of the four templates is checked and a copy with a 2 s LifeTime is served as its override,
// so the game registers them in every world with that LifeTime. On a dedicated server and on every client alike (the
// templates are the same data on both; only the world that simulates the hit, the server's or a host's, makes their
// entities). A template that is not there, runs another program or has a LifeTime already (a game update or a mod) is
// left as it is, with a line in kiln.log.
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../abilities/impact_settings.h"
#include "gamedata.h"
#include "impactlife.h"
#include "services/kiln_assets.h"

namespace kc {
namespace {

bool g_binding = false;  // when_resources_ready ran the callback at once: the resources were already up

const KilnAssetsApi* life_assets() {
    const auto* a = static_cast<const KilnAssetsApi*>(g_api->service(KilnStr{KILN_ASSETS_SERVICE, sizeof(KILN_ASSETS_SERVICE) - 1}, 1));
    return a && a->header.size >= offsetof(KilnAssetsApi, when_resources_ready) + sizeof(void*) && a->when_resources_ready && a->resource_data &&
                   a->resource_put
               ? a
               : nullptr;
}

std::string kiln_json_text() {
    char b[1024];
    size_t n = 0;
    if (!g_api->path || g_api->path(KILN_PATH_KILN, b, sizeof b, &n) != KILN_OK || !n || n >= sizeof b) return {};
    try {
        std::ifstream in(std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(b), n)) / "kiln.json", std::ios::binary);
        if (!in) return {};
        return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    } catch (...) {
        return {};
    }
}

void KILN_CALL apply_life(void*) {
    if (g_binding)
        LOGW("gamedata: impacts: the game's resources were already up when kiln.content started; the stamina impact templates may "
             "keep the game's data in this start (kiln#116)");
    const KilnAssetsApi* A = life_assets();
    const gd::TType* tt = gd::type_named("keen::ecs::TemplateResource");
    if (!A || !tt) {
        LOGW("gamedata: impacts: the stamina impact templates keep the game's data: %s", !A ? "kiln.assets' resources are not available"
                                                                                           : "this game build has no keen::ecs::TemplateResource");
        return;
    }
    uint8_t program[16];
    impactlife::parse_guid(impactlife::kProgram, program);
    unsigned done = 0, skipped = 0;
    for (const impactlife::Target& t : impactlife::kStamina) {
        KilnAssetKey key{};
        impactlife::parse_guid(t.guid, key.guid);
        key.type = tt->hash;
        key.part = 0;
        const void* p = nullptr;
        size_t n = 0;
        if (A->resource_data(&key, &p, &n) != KILN_OK || !p || !n) {
            ++skipped;
            LOGI("gamedata: impacts: %s (%s) is not in this game's data; nothing to change", t.name, t.guid);
            continue;
        }
        std::vector<uint8_t> copy;
        std::string why;
        const impactlife::Verdict v =
            impactlife::patch(tt->resolved(), static_cast<const uint8_t*>(p), n, program, impactlife::kLifeNs, &copy, &why);
        if (v != impactlife::Verdict::Patched) {
            ++skipped;
            LOGW("gamedata: impacts: %s left as it is: %s%s%s", t.name, impactlife::verdict_text(v), why.empty() ? "" : ": ", why.c_str());
            continue;
        }
        if (const KilnResult rc = A->resource_put(g_owner, &key, copy.data(), copy.size(), KILN_ASSET_PUT_OVERRIDE | KILN_ASSET_PUT_GAME_LAYOUT); rc != KILN_OK) {
            ++skipped;
            LOGW("gamedata: impacts: %s left as it is: kiln.assets refused the copy (%d)", t.name, static_cast<int>(rc));
            continue;
        }
        ++done;
    }
    LOGI("gamedata: impacts: %u of %zu stamina-damage impact templates of Chain Lightning and Lightning Channel get a %.0f s LifeTime, so "
         "each of their hits ends after it lands instead of holding the game's impact memory for the session (kiln#116; kiln.json "
         "\"impacts\": {\"staminaLifeTime\": false} switches it off)%s",
         done, std::size(impactlife::kStamina), impactlife::kLifeNs / 1e9, skipped ? "; the others keep the game's data (above)" : "");
}

}  // namespace

// kiln.content's bind (content.cpp, after gd_boot_patches_bind: its resources-ready apply runs first).
void gd_impactlife_bind() {
    const kab::iw::ImpactSettings s = kab::iw::impact_settings(kiln_json_text());
    if (!s.note.empty()) LOGW("gamedata: kiln.json: %s", s.note.c_str());
    if (!s.stamina_lifetime) {
        LOGI("gamedata: impacts: the stamina impact templates keep the game's data (kiln.json \"impacts\": {\"staminaLifeTime\": false}): "
             "each Chain Lightning or Lightning Channel stamina hit that does not empty the target's stamina holds impact memory "
             "until the world ends (kiln#116)");
        return;
    }
    const KilnAssetsApi* A = life_assets();
    if (!A) {
        LOGW("gamedata: impacts: kiln.assets' resources are not available: the stamina impact templates keep the game's data");
        return;
    }
    g_binding = true;
    if (A->when_resources_ready(&apply_life, nullptr) != KILN_OK)
        LOGW("gamedata: impacts: kiln.assets cannot say when the resources are up: the stamina impact templates keep the game's data");
    g_binding = false;
}

}  // namespace kc
