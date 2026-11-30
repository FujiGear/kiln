// SPDX-License-Identifier: MIT
// gate: binder localRender (kiln.preview's client-only producer result and owned UI play-data snapshot)
// kiln.preview: contract/lifetime and the game's gear/appearance input refresh. No preview renderer, recording hook
// or Vulkan bridge yet; ui.character_preview remains unavailable. Static store proof: character_preview_sigdb_test.py.
#include <windows.h>
#include <atomic>
#include <cstring>
#include <limits>
#include "kiln_hook.hpp"
#include "character_preview.h"
#include "character_preview_core.h"
#include "services/kiln_caps.h"
#include "services/kiln_client.h"
#include "services/kiln_hooks.h"

namespace {
std::mutex g_preview_mu; // also serializes native-image ownership with release and owner revocation
kpreview::Core g_previews; // deliberately NULL backend in step 1
const KilnClientApi* g_preview_client = nullptr;
const KilnApi* g_preview_api = nullptr;
std::atomic<uint32_t> g_preview_live{0};
kiln::MidHook2 g_preview_predicate_hook;
kpreview::InputLayout g_preview_inputs;
bool g_preview_inputs_ready = false; // protected by g_preview_mu; never advertises a rendering backend
uint64_t g_preview_copy_sequence = 0;

void update_preview_demand() { g_preview_live.store(g_previews.demand(), std::memory_order_release); }

// Installed ONLY at LocalProducer+0x97, after its local-player match and predicate call, before test al,al. Never
// patch the shared predicate, any other caller, HUD-screen selection or stock options/target. With zero demand this
// is one atomic load and no register write. The game's following test instruction sets flags as it always did.
void hk_preview_predicate(KilnRegisters& regs) {
    const uint32_t demand = g_preview_live.load(std::memory_order_acquire);
    if (demand) regs.rax = kpreview::force_result(demand, regs.rax);
}

bool copy_preview_bytes(void* to, const void* from, size_t bytes) {
    std::memcpy(to, from, bytes);
    return true;
}
// Keep SEH in a leaf without C++ lock guards. This also guards lookup, not merely the final byte copy. A stale or
// unreadable singleton must not publish even a partial snapshot. No game pointer is cached beyond this call.
bool guarded_preview_inputs(const KilnApi* api, const kpreview::InputLayout& layout, uint64_t sequence, kpreview::Inputs* out) {
    __try {
        const uintptr_t world = api->world(KILN_WORLD_CLIENT);
        constexpr char name[] = "G38UiPlayData";
        const uintptr_t play = world ? api->singleton(world, KilnStr{name, sizeof name - 1}) : 0;
        return play && kpreview::copy_inputs(reinterpret_cast<const void*>(play), layout.bytes, layout, sequence, out, &copy_preview_bytes);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        *out = {};
        return false;
    }
}

bool preview_inputs_install(const KilnApi* api, KilnOwner owner) {
    constexpr char feature[] = "ui.character_preview_backend";
    constexpr char label[] = "preview/PredicateResult";
    if (!api->feature || !api->symbol || !api->constant || !api->feature(KilnStr{feature, sizeof feature - 1})) return false;
    uintptr_t site = 0;
    if (api->symbol(KilnStr{label, sizeof label - 1}, &site) != KILN_OK || !site) return false;
    kpreview::InputLayout layout;
    const auto constant = [&](const char* name, uint32_t* out) {
        int64_t value = 0;
        if (api->constant(KilnStr{name, std::strlen(name)}, &value) != KILN_OK || value < 0 ||
            static_cast<uint64_t>(value) > std::numeric_limits<uint32_t>::max()) return false;
        *out = static_cast<uint32_t>(value);
        return true;
    };
    uint32_t prefix_bytes = 0;
    if (!constant("preview/play.prefix", &layout.prefix) || !constant("preview/play.prefix_mask", &layout.prefix_mask) ||
        !constant("preview/play.selection_mask", &layout.selection_mask) || !constant("preview/play.hair_color", &layout.hair_color) ||
        !constant("preview/play.beard_color", &layout.beard_color) || !constant("preview/play.readable_bytes", &layout.bytes) ||
        !constant("preview/play.prefix_bytes", &prefix_bytes) || prefix_bytes != kpreview::kPrefixBytes || !kpreview::valid_input_layout(layout)) return false;
    if (!g_preview_predicate_hook && !g_preview_predicate_hook.install(api, owner, site, &hk_preview_predicate, label)) {
        if (api->log) {
            const char* error = g_preview_predicate_hook.error();
            api->log(owner, KILN_LOG_WARN, KilnStr{error, std::strlen(error)});
        }
        return false;
    }
    g_preview_inputs = layout;
    return true;
}

void preview_sync() {
    // kiln.client.state is an any-thread immutable snapshot, never a direct engine call. No timer, tick subscription,
    // preview render or allocation exists when no preview is requested; the one result-site hook only loads demand.
    if (!g_preview_client) return;
    KilnClientState s{}; s.size = sizeof s;
    if (g_preview_client->state(&s) == KILN_OK) {
        const bool in_world = s.session == KILN_SESSION_HOST || s.session == KILN_SESSION_REMOTE;
        g_previews.bind(in_world ? s.client_session : 0, in_world ? s.local_player : 0, in_world ? s.generation : 0);
        update_preview_demand();
    }
}
KilnResult KILN_CALL preview_create(KilnOwner owner, uint32_t w, uint32_t h, KilnHandle* out) {
    if (!out) return KILN_ERR_INVALID_ARGUMENT;
    *out = 0;
    if (!kpreview::Core::valid_size(w, h)) return KILN_ERR_INVALID_ARGUMENT;
    std::lock_guard lock(g_preview_mu);
    preview_sync();
    const KilnHandle image = kui::image_create_preview(owner, w, h);
    if (!image) return KILN_ERR_INTERNAL;
    const auto rc = g_previews.create(owner, w, h, out, image);
    update_preview_demand();
    if (rc != KILN_OK) kui::image_free(image);
    return rc;
}
KilnResult KILN_CALL preview_resize(KilnHandle handle, uint32_t w, uint32_t h) {
    std::lock_guard lock(g_preview_mu);
    if (g_previews.demand()) preview_sync();
    const auto rc = g_previews.resize(handle, w, h);
    KilnHandle image = 0;
    if (rc == KILN_OK && g_previews.image(handle, &image) == KILN_OK && image) kui::image_preview_resize(image, w, h);
    return rc;
}
KilnResult KILN_CALL preview_info(KilnHandle handle, KilnPreviewInfo* out) {
    std::lock_guard lock(g_preview_mu);
    if (g_previews.demand()) preview_sync();
    return g_previews.info(handle, out);
}
KilnResult KILN_CALL preview_release(KilnHandle handle) {
    std::lock_guard lock(g_preview_mu);
    KilnHandle image = 0;
    const auto rc = g_previews.release(handle, &image);
    update_preview_demand();
    if (image) kui::image_free(image);
    return rc;
}
KilnResult KILN_CALL preview_image(KilnHandle handle, KilnHandle* out) {
    std::lock_guard lock(g_preview_mu);
    if (g_previews.demand()) preview_sync();
    return g_previews.image(handle, out);
}
KilnResult KILN_CALL preview_status(KilnPreviewStatus* out) {
    std::lock_guard lock(g_preview_mu);
    if (g_previews.demand()) preview_sync();
    return g_previews.status(out);
}
void KILN_CALL preview_owner_retiring(KilnOwner owner, void*) {
    std::lock_guard lock(g_preview_mu);
    for (const auto image : g_previews.revoke_owner(owner)) kui::image_free(image);
    update_preview_demand();
}
void KILN_CALL preview_world(const KilnWorldEvent* e, void*) {
    if (!e || e->kind != KILN_WORLD_CLIENT) return;
    std::lock_guard lock(g_preview_mu);
    if (g_previews.demand()) g_previews.bind(e->event == KILN_WORLD_STOPPING ? 0 : e->session, 0, e->session);
    update_preview_demand();
}
const KilnPreviewApi kPreviewTable = {{sizeof(KilnPreviewApi), KILN_PREVIEW_VERSION}, &preview_create, &preview_resize,
                                    &preview_info, &preview_release, &preview_image, &preview_status};
}

namespace kui {
const KilnPreviewApi* preview_table() { return &kPreviewTable; }
bool preview_snapshot(kpreview::Inputs* out) {
    if (!out) return false;
    *out = {};
    if (!g_preview_live.load(std::memory_order_acquire)) return false;
    std::lock_guard lock(g_preview_mu);
    const auto* api = g_preview_api;
    if (!g_preview_inputs_ready || !api || api->size < offsetof(KilnApi, on_world_thread) + sizeof(api->on_world_thread) ||
        !api->on_world_thread || !api->on_world_thread(KILN_WORLD_CLIENT) || !api->world || !api->singleton) return false;
    preview_sync();
    if (!g_preview_live.load(std::memory_order_acquire)) return false;
    const uint64_t next = g_preview_copy_sequence + 1;
    if (!guarded_preview_inputs(api, g_preview_inputs, next, out)) return false;
    g_preview_copy_sequence = next;
    return true;
}
void preview_ready(const KilnApi* api, KilnOwner owner) {
    if (!api || !api->service) return;
    const auto* client = static_cast<const KilnClientApi*>(api->service(KilnStr{KILN_CLIENT_SERVICE, sizeof(KILN_CLIENT_SERVICE) - 1}, 1));
    {
        std::lock_guard lock(g_preview_mu);
        g_preview_api = api;
        g_preview_inputs_ready = preview_inputs_install(api, owner);
        if (client && client->header.size >= offsetof(KilnClientApi, state) + sizeof(client->state) && client->state)
            g_preview_client = client;
    }
    const auto* hooks = static_cast<const KilnHooksApi*>(api->service(KilnStr{KILN_HOOKS_SERVICE, sizeof(KILN_HOOKS_SERVICE) - 1}, 2));
    KilnHandle h = 0;
    if (hooks && hooks->header.size >= offsetof(KilnHooksApi, subscribe_owner_retiring) + sizeof(hooks->subscribe_owner_retiring) &&
        hooks->subscribe_owner_retiring)
        hooks->subscribe_owner_retiring(owner, &preview_owner_retiring, nullptr, &h);
    if (api->size >= offsetof(KilnApi, subscribe_world) + sizeof(api->subscribe_world) && api->subscribe_world)
        api->subscribe_world(owner, &preview_world, nullptr, &h);
    const auto* caps = static_cast<const KilnCapsApi*>(api->service(KilnStr{KILN_CAPS_SERVICE, sizeof(KILN_CAPS_SERVICE) - 1}, 1));
    if (caps && caps->header.size >= offsetof(KilnCapsApi, report) + sizeof(caps->report) && caps->report) {
        constexpr char name[] = "ui.character_preview";
        caps->report(owner, KilnStr{name, sizeof name - 1}, KILN_CAP_UNAVAILABLE, KILN_CAP_REASON_SERVICE_MISSING,
                     KilnStr{kpreview::kNoBackend, std::strlen(kpreview::kNoBackend)});
    }
}
}
