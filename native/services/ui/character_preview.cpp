// SPDX-License-Identifier: MIT
// kiln.preview's contract-only service. No engine backend, recording hook or Vulkan bridge is installed here.
#include <cstring>
#include "character_preview.h"
#include "character_preview_core.h"
#include "services/kiln_caps.h"
#include "services/kiln_client.h"
#include "services/kiln_hooks.h"

namespace {
std::mutex g_preview_mu; // also serializes native-image ownership with release and owner revocation
kpreview::Core g_previews; // deliberately NULL backend in step 1
const KilnClientApi* g_preview_client = nullptr;

void preview_sync() {
    // kiln.client.state is an any-thread immutable snapshot, never a direct engine call. No timer, tick subscription,
    // production hook, allocation or polling exists when no preview is requested.
    if (!g_preview_client) return;
    KilnClientState s{}; s.size = sizeof s;
    if (g_preview_client->state(&s) == KILN_OK) {
        const bool in_world = s.session == KILN_SESSION_HOST || s.session == KILN_SESSION_REMOTE;
        g_previews.bind(in_world ? s.client_session : 0, in_world ? s.local_player : 0, in_world ? s.generation : 0);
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
}
void KILN_CALL preview_world(const KilnWorldEvent* e, void*) {
    if (!e || e->kind != KILN_WORLD_CLIENT) return;
    std::lock_guard lock(g_preview_mu);
    if (g_previews.demand()) g_previews.bind(e->event == KILN_WORLD_STOPPING ? 0 : e->session, 0, e->session);
}
const KilnPreviewApi kPreviewTable = {{sizeof(KilnPreviewApi), KILN_PREVIEW_VERSION}, &preview_create, &preview_resize,
                                    &preview_info, &preview_release, &preview_image, &preview_status};
}

namespace kui {
const KilnPreviewApi* preview_table() { return &kPreviewTable; }
void preview_ready(const KilnApi* api, KilnOwner owner) {
    if (!api || !api->service) return;
    const auto* client = static_cast<const KilnClientApi*>(api->service(KilnStr{KILN_CLIENT_SERVICE, sizeof(KILN_CLIENT_SERVICE) - 1}, 1));
    {
        std::lock_guard lock(g_preview_mu);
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
