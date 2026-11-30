// SPDX-License-Identifier: MIT
// Linux host only: the lifetime model and real service table, with no game, GPU or Wine.
#include <cstdio>
#include <cstring>
#include <thread>
#include <unordered_map>
#include "../character_preview.cpp"

namespace kui {
static KilnHandle next_image = 100;
static std::unordered_map<KilnHandle, KilnOwner> images;
KilnHandle image_create_preview(KilnOwner owner, uint32_t, uint32_t) {
    images[++next_image] = owner;
    return next_image;
}
void image_preview_resize(KilnHandle, uint32_t, uint32_t) {}
void image_free(KilnHandle h) { images.erase(h); }
}

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

struct FakeBackend final : kpreview::PreviewBackend {
    unsigned creates = 0, destroys = 0, sizes = 0, produces = 0, polls = 0;
    uint32_t width = 0, height = 0;
    uint64_t completed = 0, fence = 0;
    bool fail_create = false, fail_size = false, fail_frame = false, ready = true;
    KilnResult create_instance(uint32_t w, uint32_t h, uint64_t, uint32_t, uint64_t& instance) override {
        ++creates; width = w; height = h;
        instance = fail_create ? 0 : creates;
        return fail_create ? KILN_ERR_INTERNAL : KILN_OK;
    }
    void destroy_instance(uint64_t) override { ++destroys; }
    KilnResult set_size(uint64_t, uint32_t w, uint32_t h) override {
        ++sizes; width = w; height = h;
        return fail_size ? KILN_ERR_INTERNAL : KILN_OK;
    }
    kpreview::ProducedFrame produce(uint64_t, uint64_t) override {
        ++produces;
        return {fail_frame ? KILN_PREVIEW_FAILED : ready ? KILN_PREVIEW_READY : KILN_PREVIEW_WAITING,
                ++fence, fail_frame ? "fake production failed" : ""};
    }
    bool retire_done(uint64_t value) override { ++polls; return value <= completed; }
};

static KilnPreviewInfo info(kpreview::Core& core, KilnHandle h) {
    KilnPreviewInfo i{}; i.size = sizeof i;
    CHECK(core.info(h, &i) == KILN_OK);
    return i;
}

int main() {
    FakeBackend b;
    kpreview::Core core(&b);
    core.bind(10, 7, 1);
    core.tick(1);
    CHECK(b.creates == 0 && b.produces == 0 && b.polls == 0 && core.demand() == 0);
    KilnHandle h = 0, other = 0;
    CHECK(core.create(1, 0, 10, &h) == KILN_ERR_INVALID_ARGUMENT && h == 0);
    CHECK(core.create(1, 10, 4097, &h) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(core.create(1, 10, 10, nullptr) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(core.create(1, 100, 200, &h) == KILN_OK);
    CHECK(core.create(2, 40, 50, &other) == KILN_OK);
    CHECK(core.demand() == 2 && b.creates == 0);
    CHECK(info(core, h).state == KILN_PREVIEW_WAITING);
    CHECK(info(core, h).session == 10 && info(core, h).player == 7);
    KilnPreviewInfo short_info{}; short_info.size = sizeof short_info - 1;
    CHECK(core.info(h, &short_info) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(core.info(h, nullptr) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(core.resize(h, 300, 400) == KILN_OK);
    CHECK(core.resize(h, 500, 600) == KILN_OK);
    CHECK(core.resize(h, 0, 600) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(b.sizes == 0);
    core.tick(2);
    CHECK(b.creates == 2 && b.produces == 2 && b.sizes == 0);
    CHECK(info(core, h).state == KILN_PREVIEW_READY && info(core, h).frame == 2);
    CHECK(info(core, h).width == 500 && info(core, h).height == 600);
    CHECK(core.resize(h, 700, 800) == KILN_OK);
    CHECK(core.resize(h, 900, 1000) == KILN_OK);
    core.tick(3); // in flight: no resize or overwrite yet
    CHECK(b.sizes == 0 && b.produces == 2);
    b.completed = b.fence;
    core.tick(4);
    CHECK(b.sizes == 1 && b.produces == 4);
    CHECK(b.width == 900 && b.height == 1000); // only the last queued size reaches the backend
    CHECK(core.release(h) == KILN_OK);
    CHECK(core.release(h) == KILN_OK);
    CHECK(info(core, h).state == KILN_PREVIEW_ENDED && info(core, h).reason == KILN_PREVIEW_RELEASED);
    CHECK(core.resize(h, 10, 20) == KILN_ERR_UNAVAILABLE);
    CHECK(core.demand() == 1 && b.destroys == 0);
    core.revoke_owner(2);
    CHECK(core.info(other, &short_info) == KILN_ERR_INVALID_ARGUMENT);
    short_info.size = sizeof short_info;
    CHECK(core.info(other, &short_info) == KILN_ERR_NOT_FOUND);
    CHECK(core.demand() == 0);
    const auto produced = b.produces;
    core.tick(5);
    CHECK(b.destroys == 0 && b.produces == produced);
    b.completed = b.fence;
    core.tick(6);
    CHECK(b.destroys == 2 && b.produces == produced);
    const auto polls = b.polls;
    core.tick(7);
    CHECK(b.polls == polls); // drained, zero demand really does no work

    // Session, world and local-player incarnations each end all handles. Old ones never rebind.
    for (unsigned change = 0; change != 3; ++change) {
        CHECK(core.create(10 + change, 1, 4096, &h) == KILN_OK);
        core.tick(8);
        core.bind(change == 0 ? 11 : 10, change == 1 ? 8 : 7, change == 2 ? 2 : 1);
        CHECK(info(core, h).state == KILN_PREVIEW_ENDED && info(core, h).reason == KILN_PREVIEW_BINDING_CHANGED);
        CHECK(core.demand() == 0);
        core.bind(10, 7, 1);
        CHECK(info(core, h).state == KILN_PREVIEW_ENDED);
        b.completed = b.fence; core.tick(9);
        core.revoke_owner(10 + change);
    }
    // A failed backend is terminal and supplies a diagnostic, not a stale ready frame.
    b.fail_frame = true;
    CHECK(core.create(4, 10, 20, &h) == KILN_OK);
    core.tick(10);
    CHECK(info(core, h).state == KILN_PREVIEW_FAILED && std::strcmp(info(core, h).detail, "fake production failed") == 0);
    CHECK(core.demand() == 0);
    b.completed = b.fence; core.tick(11);
    core.revoke_owner(4);
    b.fail_frame = false; b.fail_create = true;
    CHECK(core.create(40, 10, 20, &h) == KILN_OK);
    core.tick(12);
    CHECK(info(core, h).state == KILN_PREVIEW_FAILED && core.demand() == 0);
    core.revoke_owner(40);
    b.fail_create = false; b.fail_size = true;
    CHECK(core.create(41, 10, 20, &h) == KILN_OK);
    core.tick(13); b.completed = b.fence;
    CHECK(core.resize(h, 20, 30) == KILN_OK);
    core.tick(14);
    CHECK(info(core, h).state == KILN_PREVIEW_FAILED && core.demand() == 0);
    core.tick(15); core.revoke_owner(41);

    kpreview::Core none;
    CHECK(none.create(0, 100, 100, &h) == KILN_OK); // owner 0 is Kiln's managed UI
    CHECK(info(none, h).state == KILN_PREVIEW_UNAVAILABLE);
    CHECK(std::strcmp(info(none, h).detail, "the character preview backend is not in this build yet") == 0);
    CHECK(none.release(h) == KILN_OK && none.release(h) == KILN_OK && none.demand() == 0);
    CHECK(info(none, h).state == KILN_PREVIEW_ENDED);
    none.revoke_owner(0);
    CHECK(none.create(0, 100, 100, &h) == KILN_ERR_REVOKED);

    // Concurrent callers may enqueue, inspect and retire, but only tick calls the backend.
    kpreview::Core concurrent;
    auto caller = [&] {
        for (int n = 0; n != 100; ++n) {
            KilnHandle x = 0;
            concurrent.create(5, 10, 10, &x);
            concurrent.resize(x, 20, 30);
            KilnPreviewInfo i{}; i.size = sizeof i;
            concurrent.info(x, &i);
            concurrent.release(x); concurrent.release(x);
        }
    };
    std::thread a(caller), c(caller); a.join(); c.join();
    CHECK(concurrent.demand() == 0);
    concurrent.revoke_owner(5);

    // Production service: a genuine UI-image record, but no backend or GPU work.
    const auto* api = kui::preview_table();
    CHECK(api->header.version == 1 && api->header.size == sizeof(KilnPreviewApi));
    KilnPreviewStatus status{}; status.size = sizeof status;
    CHECK(api->status(&status) == KILN_OK && status.installed == 0 && status.live_handles == 0);
    CHECK(api->create(6, 123, 234, &h) == KILN_OK);
    KilnPreviewInfo i{}; i.size = sizeof i;
    CHECK(api->info(h, &i) == KILN_OK && i.state == KILN_PREVIEW_UNAVAILABLE);
    CHECK(std::strcmp(i.detail, "the character preview backend is not in this build yet") == 0);
    KilnHandle image = 0;
    CHECK(api->image(h, &image) == KILN_OK && image != 0 && kui::images.count(image) == 1);
    CHECK(api->image(h, nullptr) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(api->release(h) == KILN_OK && api->release(h) == KILN_OK);
    CHECK(kui::images.empty());
    CHECK(api->info(h, &i) == KILN_OK && i.state == KILN_PREVIEW_ENDED);
    CHECK(api->image(h, &image) == KILN_OK && image == 0);
    CHECK(api->status(&status) == KILN_OK && status.live_handles == 0);
    CHECK(api->status(nullptr) == KILN_ERR_INVALID_ARGUMENT);
    status.size--;
    CHECK(api->status(&status) == KILN_ERR_INVALID_ARGUMENT);
    status.size = sizeof status;

    // The actual service follows kiln.client's snapshot, world events and native owner revocation too.
    static KilnClientState client_state{};
    static KilnClientApi client{};
    static KilnHooksApi hooks{};
    static KilnOwnerRetiringFn revoked = nullptr;
    static KilnWorldEventFn world_event = nullptr;
    client.header = {sizeof client, 1};
    client.state = [](KilnClientState* out) -> KilnResult { *out = client_state; return KILN_OK; };
    hooks.header = {sizeof hooks, 2};
    hooks.subscribe_owner_retiring = [](KilnOwner, KilnOwnerRetiringFn fn, void*, KilnHandle* out) -> KilnResult {
        revoked = fn; *out = 91; return KILN_OK;
    };
    KilnApi host{}; host.size = sizeof host;
    host.service = [](KilnStr name, uint32_t) -> const void* {
        if (std::strcmp(name.ptr, KILN_CLIENT_SERVICE) == 0) return &client;
        if (std::strcmp(name.ptr, KILN_HOOKS_SERVICE) == 0) return &hooks;
        return nullptr;
    };
    host.subscribe_world = [](KilnOwner, KilnWorldEventFn fn, void*, KilnHandle* out) -> KilnResult {
        world_event = fn; *out = 92; return KILN_OK;
    };
    kui::preview_ready(&host, 99);
    CHECK(revoked && world_event);
    client_state.session = KILN_SESSION_REMOTE; client_state.client_session = 3;
    client_state.local_player = 17; client_state.generation = 6;
    CHECK(api->create(7, 20, 30, &h) == KILN_OK);
    CHECK(api->info(h, &i) == KILN_OK && i.session == 3 && i.player == 17);
    CHECK(api->resize(h, 30, 40) == KILN_OK);
    client_state.local_player = 18;
    CHECK(api->info(h, &i) == KILN_OK && i.state == KILN_PREVIEW_ENDED && i.player == 17);
    CHECK(api->create(8, 40, 50, &other) == KILN_OK);
    CHECK(kui::images.size() == 2);
    revoked(7, nullptr);
    CHECK(kui::images.size() == 1 && api->info(h, &i) == KILN_ERR_NOT_FOUND);
    CHECK(api->release(h) == KILN_OK);
    CHECK(api->create(7, 20, 30, &h) == KILN_ERR_REVOKED && h == 0 && kui::images.size() == 1);
    KilnWorldEvent stopping{}; stopping.kind = KILN_WORLD_CLIENT; stopping.event = KILN_WORLD_STOPPING; stopping.session = 3;
    world_event(&stopping, nullptr);
    CHECK(api->info(other, &i) == KILN_OK && i.state == KILN_PREVIEW_ENDED);
    CHECK(api->image(other, &image) == KILN_OK && image == 0);
    CHECK(api->release(other) == KILN_OK && kui::images.empty());
    CHECK(api->status(&status) == KILN_OK && status.live_handles == 0);
    std::printf("character_preview_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
