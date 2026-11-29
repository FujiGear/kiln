// SPDX-License-Identifier: MIT
// kiln-emf: the EMF packages' widened settings bounds at a start (dev.32 round 3, lane G5b; owner 11-28: "EMF and SET mods
// get no limits" as Kiln mods). An EMF package writes world settings through kiln.settings under its Gate sub-owner
// "emf:<package>" (world_setting_set / _reset, api_game.cpp); a value outside the game's own range is kept for that package in
// kiln/state/settings-bounds.json ("emf", by package: services/settings/bounds.h). Here, at kiln-emf's on_ready (before the
// registry's stage), each discovered package with widened bounds gets them back as its own layer in the difficulty registry,
// "kiln-emf.<package>", submitted under an owner "settings:kiln-emf.<package>" (kiln.registry binds it to that mod id), as
// kiln-set does for SET mods (admin.inl keepSetLayers) and Kiln.Host for Kiln mods. So a value a package set without
// EMF_WS_PERSIST that a Settings.Save() kept in the world is not taken back into the game's range when the world loads (the
// beta 2 known limit). A package that is not installed at a start, or is switched off, gets no layer: removing it removes its
// bounds.
#include <filesystem>
#include <string>
#include <vector>

#include "emf_internal.h"
#include "package_owner.h"
#include "services/kiln_registry.h"
#include "../../../services/settings/bounds.h"

namespace kemf {

void settings_bounds_on_ready() {
    const std::filesystem::path file = P.state / L"settings-bounds.json";
    std::error_code ec;
    if (!std::filesystem::exists(file, ec)) {
        if (ec) logf(KILN_LOG_WARN, "settings-bounds.json could not be checked (%s): EMF packages' widened settings bounds are not kept at this start",
                     ec.message().c_str());
        return;  // nothing to keep, no word
    }
    std::string text;
    if (!read_file(file, &text)) {
        logf(KILN_LOG_WARN, "settings-bounds.json could not be read: the values EMF packages set outside the game's own range are taken "
                            "back into it at this start");
        return;
    }
    const auto store = kset::read_store(text);
    if (!store) {
        logf(KILN_LOG_WARN, "settings-bounds.json is not a file Kiln can read: the values EMF packages set outside the game's own range are "
                            "taken back into it at this start (kiln.settings keeps the file aside before it writes a new one)");
        return;
    }
    std::vector<std::string> installed;
    {
        std::lock_guard lock(g_mods_mutex);
        // review of G5b: a package switched off counts as not installed (as a .disabled Kiln mod): no layer, its values were
        // reverted at the world's load (package_owner.h)
        for (const auto& m : g_mods)
            if (!switched_off(m->status, m->enabled)) installed.push_back(m->id);
    }
    std::vector<std::string> absent;
    const std::vector<kset::SetLayer> layers = kset::emf_layers(*store, installed, &absent);
    if (!absent.empty()) {
        std::string names;
        for (const std::string& a : absent) names += (names.empty() ? "" : ", ") + a;
        logf(KILN_LOG_INFO, "widened settings bounds of EMF package(s) %s left out: not installed or switched off at this start", names.c_str());
    }
    if (layers.empty()) return;
    const auto* R = static_cast<const KilnRegistryApi*>(g_api->service(kstr(KILN_REGISTRY_SERVICE), KILN_REGISTRY_VERSION));
    if (!R || R->header.size < offsetof(KilnRegistryApi, submit) + sizeof(R->submit) || !R->status || !R->submit || !g_api->owner_create) {
        logf(KILN_LOG_WARN, "kiln.registry is not running: the values EMF packages set outside the game's own range are taken back into it "
                            "at this start");
        return;
    }
    KilnRegistryStatus st{};
    st.size = sizeof st;
    if (R->status(&st) != KILN_OK || st.phase != KILN_REGISTRY_PHASE_NONE) {
        logf(KILN_LOG_WARN, "the registry's stage already ran: the values EMF packages set outside the game's own range are taken back into "
                            "it at this start");
        return;
    }
    for (const kset::SetLayer& layer : layers) {
        const std::string id = "settings:" + layer.mod;
        const KilnOwner owner = g_api->owner_create(kstr(id));
        KilnRegistrySubmitResult res{};
        res.size = sizeof res;
        char report[1024] = {};
        size_t len = 0;
        const KilnResult rc = owner ? R->submit(owner, KilnStr{layer.ir.data(), layer.ir.size()}, &res, report, sizeof report, &len)
                                    : KILN_ERR_INVALID_ARGUMENT;
        if (rc != KILN_OK) {
            if (owner && g_api->owner_revoke) g_api->owner_revoke(owner);
            logf(KILN_LOG_WARN, "%s: its widened settings bounds were not taken by kiln.registry (%d%s%s): the values it set outside the game's "
                                "own range are taken back into it at this start",
                 layer.folder.c_str(), static_cast<int>(rc), report[0] ? ", " : "", report);
            continue;
        }
        if (Mod* m = find_mod(layer.folder))
            mod_logf(m, KILN_LOG_INFO, "the settings it set outside the game's own range keep their bounds at this start (its layer %s in the "
                                       "difficulty registry, source kiln.settings): %s",
                     layer.mod.c_str(), layer.fields.c_str());
    }
}

}  // namespace kemf
