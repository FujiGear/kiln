// SPDX-License-Identifier: MIT
// Linux host only (kiln#167 step 2c): kiln.preview's engine backend. Part 1 drives the pure backend
// (character_preview_backend.h) with a fake engine; part 2 drives the real service glue (character_preview.cpp) through
// its three recording hooks over fake game memory and fake engine functions. No game, GPU or Wine.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>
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
static uint64_t presents = 0;
uint64_t vk_presents() { return presents; }
}

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

using namespace kpreview;

static Guid guid_of(std::initializer_list<int> bytes) {
    Guid g{};
    size_t n = 0;
    for (const int b : bytes) g[n++] = static_cast<uint8_t>(b);
    return g;
}
template <class T> static T at(const Options& o, size_t offset) {
    T v{};
    std::memcpy(&v, o.data() + offset, sizeof v);
    return v;
}

// ---------------- part 0: pure rules ----------------
static void pure_rules() {
    // the engine clock (0x140861990+0x3e8..+0x43f)
    constexpr int64_t inf = INT64_MAX, ninf = INT64_MIN;
    CHECK(elapsed_time(1000, 400) == 600 && elapsed_time(5, 5) == 0 && elapsed_time(-3, 4) == -7);
    CHECK(elapsed_time(inf, inf) == 0 && elapsed_time(inf, 7) == inf && elapsed_time(ninf, ninf) == 0);
    CHECK(elapsed_time(ninf, 7) == ninf && elapsed_time(7, inf) == ninf && elapsed_time(7, ninf) == inf);
    // GUIDs as 0x1402b1ab0 parses them, and 0x140223400's hash
    Guid g{};
    CHECK(parse_engine_guid("d86c7efa-d930-40d3-b1df-348406c20af4", 36, &g));
    CHECK(g == guid_of({0xfa, 0x7e, 0x6c, 0xd8, 0x30, 0xd9, 0xd3, 0x40, 0xb1, 0xdf, 0x34, 0x84, 0x06, 0xc2, 0x0a, 0xf4}));
    CHECK(parse_engine_guid("001b080f-0069-419c-b981-5ca01ffcb1d1", 36, &g) && engine_guid_hash(g) == 0x9e099cfcu);
    CHECK(parse_engine_guid("853BC4C5-C554-4416-B5B9-122AED6659C6", 36, &g));
    CHECK(g == guid_of({0xc5, 0xc4, 0x3b, 0x85, 0x54, 0xc5, 0x16, 0x44, 0xb5, 0xb9, 0x12, 0x2a, 0xed, 0x66, 0x59, 0xc6}));
    CHECK(!parse_engine_guid("d86c7efa-d930-40d3-b1df-348406c20af", 35, &g));
    CHECK(!parse_engine_guid("d86c7efa_d930-40d3-b1df-348406c20af4", 36, &g));
    CHECK(!parse_engine_guid("d86c7efa-d930-40d3-b1df-348406c20afg", 36, &g));
    CHECK(engine_guid_hash(Guid{}) == 0 && !initialized(Guid{}));
    // the camera: look-at and distance as authored, pitch/yaw/FOV times degrees-to-radians
    const float raw[7] = {1, 2, 3, 4, 90, 180, 45};
    const float d2r = static_cast<float>(3.14159265358979323846 / 180.0);
    const Camera cam = camera_from_view(raw, d2r);
    CHECK(cam.v[0] == 1 && cam.v[3] == 4 && cam.v[4] == 90 * d2r && cam.v[5] == 180 * d2r && cam.v[6] == 45 * d2r);
    // fences: two more engine frames by epoch AND presents, even from a zero present origin
    const uint64_t f = fence_of({10, 50});
    CHECK(fence_done(0, {0, 0}) && !fence_done(f, {11, 60}) && !fence_done(f, {12, 51}) && fence_done(f, {12, 52}));
    CHECK(!fence_done(fence_of({10, 0}), {12, 0}) && !fence_done(fence_of({10, 0}), {11, 900}));
    CHECK(!fence_done(fence_of({10, 0}), {12, 1}) && fence_done(fence_of({10, 0}), {12, 2}));
    CHECK(fence_done(fence_of({0xffffffffu, 0xffffffffu}), {1, 1}));  // wraps
    // the options record: every field of the stock description's tail, zero padding, the validity byte
    Inputs in;
    for (size_t n = 0; n != kPrefixBytes; ++n) in.prefix[n] = static_cast<uint8_t>(n * 7);
    in.prefix_mask = 0x11; in.selection_mask = 0x22; in.hair_color = 0x33; in.beard_color = 0x44; in.gender = 1;
    SceneRefs refs;
    refs.scene.fill(0x5c); refs.post.fill(0x9d);
    DescriptionConstants k;
    k.animation.fill(0xa1); k.gender0.fill(0xb0); k.gender1.fill(0xb1); k.hash = 0x9e099cfc;
    Options o;
    o.fill(0xee);
    build_options(o, in, cam, refs, k, 0.5f, 320, 240);
    using L = OptionsLayout;
    CHECK(std::memcmp(o.data(), in.prefix.data(), kPrefixBytes) == 0);
    CHECK(at<float>(o, L::camera) == 1 && at<float>(o, L::camera + 24) == 45 * d2r);
    CHECK(at<float>(o, L::rect) == 0 && at<float>(o, L::rect + 4) == 0 && at<float>(o, L::rect + 8) == 320 && at<float>(o, L::rect + 12) == 240);
    CHECK(o[L::scene] == 0x5c && o[L::scene + 15] == 0x5c && o[L::post] == 0x9d && o[L::post + 15] == 0x9d);
    CHECK(o[L::animation] == 0xa1 && o[L::gender] == 0xb1 && o[L::gender + 15] == 0xb1);
    CHECK(o[L::flag0] == 0 && o[L::flag1] == 1 && o[0x8ae] == 0 && o[0x8af] == 0);
    CHECK(at<uint32_t>(o, L::hair) == 0x33 && at<uint32_t>(o, L::beard) == 0x44 && at<uint32_t>(o, L::hash) == 0x9e099cfc);
    CHECK(at<float>(o, L::rotation) == 0.5f && at<float>(o, L::optional_value) == 0 && o[L::optional_on] == 0);
    CHECK(o[0x8c5] == 0 && o[0x8c6] == 0 && o[0x8c7] == 0);
    CHECK(at<uint32_t>(o, L::prefix_mask) == 0x11 && at<uint32_t>(o, L::selection_mask) == 0x22);
    CHECK(o[L::valid] == 1 && o[0x8d1] == 0 && o[0x8d2] == 0 && o[0x8d3] == 0 && o.size() == 0x8d4);
    in.gender = 0;
    build_options(o, in, cam, refs, k, 0, 1, 1);
    CHECK(o[L::gender] == 0xb0);
    in.gender = 2;
    build_options(o, in, cam, refs, k, 0, 1, 1);
    CHECK(o[L::gender] == 0 && o[L::gender + 15] == 0);  // any other value: the zero GUID, as stock
}

// ---------------- part 1: the backend over a fake engine ----------------
struct FakeEngine final : Engine {
    unsigned creates = 0, destroys = 0, allocs = 0, releases = 0, updates = 0, renders = 0;
    bool fail_create = false, fault_render = false, pending = false, fault_alloc = false, skip_render = false;
    uint64_t next_ref = 0x5000;
    std::set<uint64_t> live_refs;
    std::set<uintptr_t> live_previews;
    std::vector<uint64_t> rendered, released;
    std::vector<std::pair<uint32_t, uint32_t>> sizes;
    std::map<uint64_t, std::pair<uint32_t, uint32_t>> ref_size;
    int64_t elapsed = -1, now = -1;
    uintptr_t context = 0, destroyed_with = 0;
    Call create(uintptr_t client, uintptr_t* preview) override {
        ++creates;
        if (fail_create) return Call::failed;
        *preview = 0x7000 + creates + (client << 8);
        live_previews.insert(*preview);
        return Call::ok;
    }
    Call destroy(uintptr_t client, uintptr_t preview) override {
        ++destroys;
        destroyed_with = client;
        live_previews.erase(preview);
        return Call::ok;
    }
    Call allocate(uintptr_t, uint32_t w, uint32_t h, ImageRef* out) override {
        ++allocs;
        if (fault_alloc) return Call::faulted;
        out->lo = ++next_ref; out->hi = 7;
        live_refs.insert(out->lo);
        sizes.push_back({w, h});
        ref_size[out->lo] = {w, h};
        return Call::ok;
    }
    Call release(uintptr_t, ImageRef* ref) override {
        ++releases;
        released.push_back(ref->lo);
        live_refs.erase(ref->lo);
        *ref = {};
        return Call::ok;
    }
    Call update(uintptr_t, const Options&, int64_t n, int64_t e) override {
        ++updates; now = n; elapsed = e;
        return Call::ok;
    }
    Call render(uintptr_t, const ImageRef& target, uintptr_t ctx, const Options& o) override {
        if (fault_render) return Call::faulted;
        if (skip_render) return Call::failed;  // resources unresolved: Render returns without recording
        ++renders;
        rendered.push_back(target.lo);
        context = ctx;
        return o[OptionsLayout::valid] == 1 ? Call::ok : Call::failed;
    }
    Call published(const ImageRef& target, PublishedTarget* out) override {
        if (pending) return Call::failed;
        out->width = ref_size[target.lo].first; out->height = ref_size[target.lo].second; out->format = 0x25;
        return Call::ok;
    }
};

static FrameState frame_at(uint32_t epoch, uint32_t presents, bool inputs = true, uintptr_t client = 0xC1) {
    FrameState f;
    f.app = 0xA11; f.client = client; f.context = 0xF00 + epoch; f.ready = client != 0; f.inputs = inputs;
    f.now = epoch * 1000; f.previous = f.now - 16;
    f.clock = {epoch, presents};
    f.refs.scene.fill(1); f.refs.post.fill(2);
    return f;
}
static void run(Core& core, Backend& b, const FrameState& f) {
    b.begin_frame(f);
    core.drain();
    if (f.inputs && f.ready) core.produce_all(f.clock.epoch);
    b.end_frame();
}
static KilnPreviewInfo info(Core& core, KilnHandle h) {
    KilnPreviewInfo i{}; i.size = sizeof i;
    CHECK(core.info(h, &i) == KILN_OK);
    return i;
}

static void backend_contract() {
    FakeEngine e;
    Backend b(e, DescriptionConstants{});
    Core core;
    CHECK(core.attach(&b, false));
    core.bind(3, 17, 1);
    // demand 0: a frame retires nothing, calls nothing
    run(core, b, frame_at(1, 1));
    CHECK(e.creates == 0 && e.allocs == 0 && e.updates == 0 && e.renders == 0 && !core.busy());
    KilnHandle h = 0;
    CHECK(core.create(1, 64, 48, &h) == KILN_OK && core.busy());
    // no fresh snapshot: no instance, no render
    run(core, b, frame_at(2, 2, false));
    CHECK(e.creates == 0 && e.renders == 0 && info(core, h).state == KILN_PREVIEW_WAITING);
    // no frame context: the instance may exist, nothing is recorded
    FrameState nocontext = frame_at(3, 3);
    nocontext.context = 0;
    run(core, b, nocontext);
    CHECK(e.creates == 1 && e.allocs == 0 && e.updates == 0 && e.renders == 0 && info(core, h).state == KILN_PREVIEW_WAITING);
    // two-slot rotation: slot 0, slot 1, slot 0 again once its frame is two engine frames old
    run(core, b, frame_at(4, 4));
    CHECK(e.allocs == 1 && e.renders == 1 && e.context == 0xF04 && e.elapsed == 16 && e.now == 4000);
    CHECK(info(core, h).state == KILN_PREVIEW_READY && info(core, h).frame == 4);
    PublishedTarget p;
    CHECK(core.published(h, &p) == KILN_OK && p.slot == 0 && p.width == 64 && p.height == 48 && p.format == 0x25 && p.frame == 4);
    const uint64_t slot0 = p.ref.lo;
    run(core, b, frame_at(5, 5));
    CHECK(e.allocs == 2 && e.renders == 2 && e.elapsed == 1000);  // the instance's own clock from the second update on
    CHECK(core.published(h, &p) == KILN_OK && p.slot == 1 && p.ref.lo != slot0 && p.frame == 5);
    const uint64_t slot1 = p.ref.lo;
    run(core, b, frame_at(6, 6));
    CHECK(e.allocs == 2 && e.renders == 3 && e.rendered.back() == slot0);
    CHECK(core.published(h, &p) == KILN_OK && p.slot == 0 && p.ref.lo == slot0);
    // a second recording in the same engine frame (epoch moves, presents do not): slot 1 is still in flight
    run(core, b, frame_at(7, 6));
    CHECK(e.renders == 3 && info(core, h).state == KILN_PREVIEW_READY && info(core, h).frame == 6);
    // once presents caught up as well, slot 1 (epoch 5, presents 5) is reused
    run(core, b, frame_at(7, 9));
    CHECK(e.renders == 4 && e.rendered.back() == slot1);
    // an extra presenter (frame generation: presents move faster than frames) cannot age a fence by itself either:
    // slot 0 was used at epoch 6
    run(core, b, frame_at(7, 20));
    CHECK(e.renders == 4);
    run(core, b, frame_at(8, 20));
    CHECK(e.renders == 5 && e.rendered.back() == slot0 && e.allocs == 2);
    // No presents since use: recording-hook calls alone never prove target completion.
    CHECK(!fence_done(fence_of({8, 0}), {10, 0}));
    core.revoke_owner(1);
}

// A zero present counter is a real origin, not evidence that recording alone proves completion.
static void backend_zero_presents() {
    FakeEngine e;
    Backend b(e, DescriptionConstants{});
    Core core(&b, false);
    core.bind(3, 17, 1);
    KilnHandle h = 0;
    CHECK(core.create(1, 64, 48, &h) == KILN_OK);
    run(core, b, frame_at(1, 0));
    run(core, b, frame_at(2, 0));
    run(core, b, frame_at(3, 0));
    CHECK(e.renders == 2);  // slot 0 is still in flight even after two recording-hook calls
    CHECK(core.release(h) == KILN_OK);
    run(core, b, frame_at(4, 0));
    CHECK(e.destroys == 0 && e.releases == 0 && core.busy());
    run(core, b, frame_at(5, 1));
    CHECK(e.destroys == 0 && e.releases == 0 && core.busy());
    run(core, b, frame_at(6, 2));
    CHECK(e.destroys == 1 && e.releases == 2 && !core.busy());
}

static void backend_lifetime() {
    // resize: new targets at once, the replaced ones retire through their own fences; destroy waits for the last use
    FakeEngine e;
    Backend b(e, DescriptionConstants{});
    Core core;
    CHECK(core.attach(&b, false));
    core.bind(3, 17, 1);
    KilnHandle h = 0;
    CHECK(core.create(1, 64, 48, &h) == KILN_OK);
    run(core, b, frame_at(1, 1));
    run(core, b, frame_at(2, 2));
    CHECK(e.allocs == 2 && e.renders == 2 && e.live_refs.size() == 2);
    const std::set<uint64_t> old_refs = e.live_refs;
    CHECK(core.resize(h, 100, 80) == KILN_OK && core.resize(h, 128, 96) == KILN_OK);
    run(core, b, frame_at(3, 3));
    CHECK(e.allocs == 3 && e.sizes.back() == std::make_pair(128u, 96u) && e.releases == 0);  // old ones still in flight
    CHECK(core.retiring() == 2 && b.targets() == 3);
    PublishedTarget p;
    CHECK(core.published(h, &p) == KILN_OK && p.width == 128 && p.height == 96 && p.slot == 0);
    run(core, b, frame_at(4, 4));  // the old slot 0 (epoch 1) and slot 1 (epoch 2) are two frames old now
    CHECK(e.releases == 2 && std::set<uint64_t>(e.released.begin(), e.released.end()) == old_refs && core.retiring() == 0);
    // pending targets publish nothing: the handle stays WAITING after a resize until a target is really produced
    e.pending = true;
    CHECK(core.resize(h, 32, 32) == KILN_OK);
    run(core, b, frame_at(5, 5));
    CHECK(info(core, h).state == KILN_PREVIEW_WAITING && core.published(h, &p) == KILN_ERR_UNAVAILABLE && e.renders == 5);
    e.pending = false;
    run(core, b, frame_at(6, 6));
    CHECK(info(core, h).state == KILN_PREVIEW_READY && info(core, h).frame == 6);
    // release: the instance is destroyed (and its targets released) only after its last use is two frames old
    const unsigned releases = e.releases;
    CHECK(core.release(h) == KILN_OK && core.busy());
    run(core, b, frame_at(7, 7));
    CHECK(e.destroys == 0 && core.busy());
    run(core, b, frame_at(8, 8));
    CHECK(e.destroys == 1 && e.live_previews.empty() && e.live_refs.empty() && e.releases > releases && !core.busy());
    CHECK(b.instances() == 0 && b.targets() == 0);
    // owner revocation frees the instance and the targets the same way
    KilnHandle r1 = 0, r2 = 0;
    CHECK(core.create(5, 16, 16, &r1) == KILN_OK && core.create(5, 16, 16, &r2) == KILN_OK);
    run(core, b, frame_at(9, 9));
    run(core, b, frame_at(10, 10));
    CHECK(e.live_previews.size() == 2 && e.live_refs.size() == 4);
    core.revoke_owner(5);
    CHECK(core.demand() == 0 && core.busy());
    run(core, b, frame_at(11, 11));
    CHECK(e.live_previews.size() == 2);
    run(core, b, frame_at(12, 12));
    CHECK(e.live_previews.empty() && e.live_refs.empty() && !core.busy());
    const unsigned calls = e.creates + e.allocs + e.releases + e.destroys + e.updates + e.renders;
    run(core, b, frame_at(13, 13));
    CHECK(calls == e.creates + e.allocs + e.releases + e.destroys + e.updates + e.renders);  // drained: no work at all
    // the client's teardown destroys the engine preview at once; the targets still retire through their fences
    KilnHandle t = 0;
    CHECK(core.create(6, 16, 16, &t) == KILN_OK);
    run(core, b, frame_at(14, 14));
    CHECK(e.live_previews.size() == 1 && b.live_engine_previews() == 1);
    core.end_all(KILN_PREVIEW_ENDED, KILN_PREVIEW_BINDING_CHANGED, "the client session ended");
    b.teardown(0xC1);
    CHECK(e.live_previews.empty() && e.destroyed_with == 0xC1 && e.live_refs.size() == 1 && info(core, t).state == KILN_PREVIEW_ENDED);
    const unsigned destroys = e.destroys;
    run(core, b, frame_at(15, 15, true, 0));  // no client any more: targets release (application-owned), no destroy
    run(core, b, frame_at(16, 16, true, 0));
    CHECK(e.live_refs.empty() && e.destroys == destroys && !core.busy());
    core.revoke_owner(6);
    // an instance whose client went away without the teardown guard is abandoned, never destroyed through another C
    KilnHandle m = 0;
    CHECK(core.create(7, 16, 16, &m) == KILN_OK);
    run(core, b, frame_at(17, 17));
    CHECK(core.release(m) == KILN_OK);
    run(core, b, frame_at(18, 18, true, 0xC9));
    run(core, b, frame_at(19, 19, true, 0xC9));
    CHECK(e.destroys == destroys && b.instances() == 0 && !core.busy());
    core.revoke_owner(7);
    // creation refused by the engine: FAILED, nothing allocated
    e.fail_create = true;
    KilnHandle c = 0;
    CHECK(core.create(8, 16, 16, &c) == KILN_OK);
    const unsigned allocs = e.allocs;
    run(core, b, frame_at(20, 20));
    CHECK(info(core, c).state == KILN_PREVIEW_FAILED && e.allocs == allocs && core.demand() == 0);
    core.revoke_owner(8);
}

static void backend_foreign_teardown() {
    FakeEngine e;
    Backend b(e, DescriptionConstants{});
    Core core(&b, false);
    core.bind(3, 17, 1);
    KilnHandle h = 0;
    CHECK(core.create(1, 64, 48, &h) == KILN_OK);
    run(core, b, frame_at(1, 1));  // built from client C1
    core.end_all(KILN_PREVIEW_ENDED, KILN_PREVIEW_BINDING_CHANGED, "the client session ended");
    b.teardown(0xC2);  // C1's shutdown was missed: only a different, now-live client is known
    CHECK(b.live_engine_previews() == 0 && e.destroys == 0);  // C1 must be abandoned NOW
    run(core, b, frame_at(3, 3, true, 0xC1));  // a new client can reuse C1's numeric address before the fence drains
    CHECK(e.destroys == 0 && b.instances() == 0 && e.live_refs.empty() && !core.busy());
}

static void backend_publication() {
    FakeEngine e;
    Backend b(e, DescriptionConstants{});
    Core core(&b, false);
    core.bind(3, 17, 1);
    KilnHandle h = 0;
    CHECK(core.create(1, 64, 48, &h) == KILN_OK);
    e.skip_render = true;
    run(core, b, frame_at(1, 1));
    PublishedTarget p;
    CHECK(info(core, h).state == KILN_PREVIEW_WAITING && core.published(h, &p) == KILN_ERR_UNAVAILABLE);
    e.skip_render = false;
    run(core, b, frame_at(2, 2));
    CHECK(info(core, h).state == KILN_PREVIEW_READY && info(core, h).frame == 2);
    e.skip_render = true;
    run(core, b, frame_at(3, 3));
    CHECK(info(core, h).frame == 2 && core.published(h, &p) == KILN_OK && p.frame == 2);
    core.release(h);
    run(core, b, frame_at(5, 5));
    CHECK(e.live_refs.empty() && e.live_previews.empty());
}

static void backend_fault() {
    FakeEngine e;
    Backend b(e, DescriptionConstants{});
    Core core;
    CHECK(core.attach(&b, false));
    core.bind(3, 17, 1);
    KilnHandle a = 0, z = 0;
    CHECK(core.create(1, 16, 16, &a) == KILN_OK && core.create(2, 16, 16, &z) == KILN_OK);
    run(core, b, frame_at(1, 1));
    CHECK(e.renders == 2 && e.live_previews.size() == 2);
    e.fault_render = true;
    b.begin_frame(frame_at(2, 2));
    core.drain();
    core.produce_all(2);
    b.end_frame();
    char why[128];
    CHECK(b.take_fault(why) && std::strstr(why, "recording a preview frame") && !b.take_fault(why));
    core.disable(why);
    CHECK(info(core, a).state == KILN_PREVIEW_FAILED && info(core, z).state == KILN_PREVIEW_FAILED);
    CHECK(std::strstr(info(core, a).detail, "faulted") && std::strstr(info(core, z).detail, "faulted"));
    CHECK(b.disabled() && core.demand() == 0);
    KilnHandle late = 0;
    CHECK(core.create(3, 16, 16, &late) == KILN_OK && info(core, late).state == KILN_PREVIEW_FAILED);
    e.fault_render = false;
    const unsigned updates = e.updates, renders = e.renders, creates = e.creates;
    run(core, b, frame_at(3, 3));
    run(core, b, frame_at(4, 4));
    run(core, b, frame_at(5, 5));
    CHECK(e.updates == updates && e.renders == renders && e.creates == creates);  // the backend is off for the session
    // the faulting instance and its targets are abandoned; the other one still retires normally
    CHECK(e.live_previews.size() == 1 && e.destroys == 1 && !core.busy());
    core.revoke_owner(1); core.revoke_owner(2); core.revoke_owner(3);
    // a fault while allocating is a fault too
    FakeEngine e2;
    Backend b2(e2, DescriptionConstants{});
    Core core2;
    CHECK(core2.attach(&b2, false));
    core2.bind(3, 17, 1);
    e2.fault_alloc = true;
    CHECK(core2.create(1, 16, 16, &a) == KILN_OK);
    run(core2, b2, frame_at(1, 1));
    CHECK(b2.take_fault(why) && std::strstr(why, "allocating") && info(core2, a).state == KILN_PREVIEW_FAILED);
    core2.disable(why);
    run(core2, b2, frame_at(2, 2));
    run(core2, b2, frame_at(3, 3));
    CHECK(e2.live_previews.empty() && e2.destroys == 1 && !core2.busy());  // cleanup continues after the fault
}

// ---------------- part 2: the service glue through its hooks ----------------
namespace game {
struct Calls {
    unsigned factory = 0, destroy = 0, update = 0, render = 0, allocate = 0, release = 0, pending = 0;
    bool fault_render = false, skip_render = false;
    uint64_t next = 0x9000;
    std::vector<std::vector<uint8_t>> descs;
    std::vector<uint64_t> rendered;
    uintptr_t context = 0, allocator = 0, destroyed_allocator = 0;
    uint64_t optional = 99;
    std::vector<uint8_t> options;
    int64_t now = 0, elapsed = 0;
    std::vector<uint8_t> config;
    std::set<uintptr_t> previews;
    std::set<uint64_t> refs;
} calls;
std::map<uint64_t, std::pair<uint32_t, uint32_t>> sizes;
void* factory(void* result, void* allocator, const void* config) {
    ++calls.factory;
    calls.allocator = reinterpret_cast<uintptr_t>(allocator);
    calls.config.assign(static_cast<const uint8_t*>(config), static_cast<const uint8_t*>(config) + 0x30);
    auto* r = static_cast<uint8_t*>(result);
    r[0] = 0;
    static uint8_t storage[32][0x510] = {};  // real memory for the instance's recording-status byte
    const uintptr_t preview = reinterpret_cast<uintptr_t>(storage[calls.factory % 32]);
    std::memset(reinterpret_cast<void*>(preview), 0, 0x510);
    std::memcpy(r + 8, &preview, 8);
    calls.previews.insert(preview);
    return result;
}
void destroy(void* allocator, void* preview) {
    ++calls.destroy;
    calls.destroyed_allocator = reinterpret_cast<uintptr_t>(allocator);
    calls.previews.erase(reinterpret_cast<uintptr_t>(preview));
}
void update(void*, const void* options, int64_t now, int64_t elapsed) {
    ++calls.update;
    calls.options.assign(static_cast<const uint8_t*>(options), static_cast<const uint8_t*>(options) + 0x8d4);
    calls.now = now; calls.elapsed = elapsed;
}
void render(void* preview, void* target, uint64_t optional, void* context, const void*) {
    if (calls.fault_render) throw 1;  // the host Windows shim turns __except into catch(...)
    if (calls.skip_render) return;  // matches Render's resource/revision early exits; leaves +0x508 untouched
    static_cast<uint8_t*>(preview)[0x508] = 1;  // Render+0x6f9: inner recording returned all readiness bits (0x7ff)
    ++calls.render;
    uint64_t lo = 0;
    std::memcpy(&lo, target, 8);
    calls.rendered.push_back(lo);
    calls.optional = optional;
    calls.context = reinterpret_cast<uintptr_t>(context);
}
void* allocate(void* out, void*, const void* desc) {
    ++calls.allocate;
    calls.descs.emplace_back(static_cast<const uint8_t*>(desc), static_cast<const uint8_t*>(desc) + 0x30);
    const uint64_t ref[2] = {++calls.next, 0x30000};
    std::memcpy(out, ref, 16);
    uint32_t w = 0, h = 0;
    std::memcpy(&w, static_cast<const uint8_t*>(desc) + 4, 4);
    std::memcpy(&h, static_cast<const uint8_t*>(desc) + 8, 4);
    sizes[ref[0]] = {w, h};
    calls.refs.insert(ref[0]);
    return out;
}
void release(void*, void* ref) {
    ++calls.release;
    uint64_t lo = 0;
    std::memcpy(&lo, ref, 8);
    calls.refs.erase(lo);
    std::memset(ref, 0, 16);
}
void* owner(void* renderer) { return static_cast<uint8_t*>(renderer) + 1; }
uint8_t format(void*) { return 0x25; }
bool pending(const void*) { ++calls.pending; return false; }
uint64_t size(const void* ref) {
    uint64_t lo = 0;
    std::memcpy(&lo, ref, 8);
    return static_cast<uint64_t>(sizes[lo].second) << 32 | sizes[lo].first;
}
uint8_t format_of(const void*) { return 0x25; }
}  // namespace game

static void glue() {
    // game memory: the application, the client chain, the UI context, the bundle, the resource directory, play data
    static std::vector<uint8_t> app(0x352b0), client_host(0x1c0), client(0x47d4e8), ui(0xd8), bundle(0xd188), owner(0x50),
        directory(0x920), renderer(0x10), play(0x1134);
    static uintptr_t ui_context = reinterpret_cast<uintptr_t>(ui.data()), slot = reinterpret_cast<uintptr_t>(owner.data());
    static const char animation_text[] = "d86c7efa-d930-40d3-b1df-348406c20af4";
    static const char hash_text[] = "001b080f-0069-419c-b981-5ca01ffcb1d1";
    static const uint8_t gender0[16] = {0xc5, 0xc4, 0x3b, 0x85, 0x54, 0xc5, 0x16, 0x44, 0xb5, 0xb9, 0x12, 0x2a, 0xed, 0x66, 0x59, 0xc6};
    static const uint8_t gender1[16] = {0x2b, 0x4a, 0x95, 0x67, 0x77, 0x73, 0xdd, 0x4a, 0xb3, 0x67, 0x46, 0xea, 0x8a, 0x4f, 0x17, 0xce};
    static const float d2r = static_cast<float>(3.14159265358979323846 / 180.0);
    static const uint64_t factory_size = 0;
    const auto put = [](std::vector<uint8_t>& v, size_t at, uint64_t value, size_t n = 8) { std::memcpy(v.data() + at, &value, n); };
    const auto addr = [](std::vector<uint8_t>& v) { return reinterpret_cast<uintptr_t>(v.data()); };
    put(app, 0x352a0, addr(client_host));
    put(app, 0x5a0, addr(renderer));
    put(client_host, 0x1b8, addr(client));
    put(client, 0, 0xA110C);            // allocator
    put(client, 0x58, 0x5E5);           // resources
    put(client, 0x50, 0x2E2);           // renderer system
    put(client, 0x10, 0x10);            // shared
    put(client, 0x466af8, 0xC0102);     // color helper
    put(client, 0x466b00, 0x570C);      // the stock preview lives
    put(client, 0x188, 1);
    put(client, 0x47d4e0, 1);
    put(client, 0x47d4c8, 5000);        // engine clock now
    put(client, 0x47d4d0, 4984);        // previous
    put(ui, 0xc8, addr(bundle));
    put(ui, 0xd0, reinterpret_cast<uintptr_t>(&slot));
    put(owner, 0x48, addr(directory));
    std::memset(directory.data() + 0x8d0, 0x5c, 16);
    std::memset(directory.data() + 0x910, 0x9d, 16);
    const float view[7] = {1, 2, 3, 4, 90, 180, 45};
    std::memcpy(bundle.data() + 0xd168, view, sizeof view);
    for (size_t n = 0; n != 0x840; ++n) play[0x8c0 + n] = static_cast<uint8_t>(n);
    put(play, 0x112c, 0x1234, 4); put(play, 0x1130, 0x5678, 4); put(play, 0x1114, 17, 4); put(play, 0x1118, 23, 4);
    play[0x1100] = 1;

    static std::map<std::string, uintptr_t> symbols = {
        {"preview/PredicateResult", 0x140388ef7}, {"preview/RecordFrame", 0x140861990}, {"preview/RecordHook", 0x140861f7f},
        {"preview/TeardownHook", 0x14084e7e6},
        {"preview/Factory", reinterpret_cast<uintptr_t>(&game::factory)}, {"preview/Destroy", reinterpret_cast<uintptr_t>(&game::destroy)},
        {"preview/Update", reinterpret_cast<uintptr_t>(&game::update)}, {"preview/Render", reinterpret_cast<uintptr_t>(&game::render)},
        {"preview/ImageAllocate", reinterpret_cast<uintptr_t>(&game::allocate)},
        {"preview/ImageRelease", reinterpret_cast<uintptr_t>(&game::release)},
        {"preview/RenderGraphOwner", reinterpret_cast<uintptr_t>(&game::owner)},
        {"preview/ImageFormat", reinterpret_cast<uintptr_t>(&game::format)},
        {"preview/ImagePending", reinterpret_cast<uintptr_t>(&game::pending)},
        {"preview/ImageSize", reinterpret_cast<uintptr_t>(&game::size)},
        {"preview/ImageFormatOf", reinterpret_cast<uintptr_t>(&game::format_of)},
        {"preview/FactorySize", reinterpret_cast<uintptr_t>(&factory_size)},
        {"preview/UiContext", reinterpret_cast<uintptr_t>(&ui_context)},
        {"preview/AnimationGuidText", reinterpret_cast<uintptr_t>(animation_text)},
        {"preview/HashGuidText", reinterpret_cast<uintptr_t>(hash_text)},
        {"preview/Gender0Guid", reinterpret_cast<uintptr_t>(gender0)}, {"preview/Gender1Guid", reinterpret_cast<uintptr_t>(gender1)},
        {"preview/DegreesToRadians", reinterpret_cast<uintptr_t>(&d2r)},
    };
    static std::map<std::string, int64_t> constants = {
        {"preview/play.prefix", 0x8c0}, {"preview/play.prefix_mask", 0x112c}, {"preview/play.selection_mask", 0x1130},
        {"preview/play.hair_color", 0x1114}, {"preview/play.beard_color", 0x1118}, {"preview/play.setup", 0x1100},
        {"preview/play.readable_bytes", 0x1134}, {"preview/play.prefix_bytes", 0x840},
        {"preview/frame.context.disp8", 0xc8}, {"preview/app.options", 0x34428}, {"preview/app.client_host", 0x352a0},
        {"preview/client_host.client", 0x1b8}, {"preview/client.ready", 0x188}, {"preview/client.started", 0x47d4e0},
        {"preview/client.preview", 0x466b00}, {"preview/client.time", 0x47d4c8}, {"preview/client.time_prev", 0x47d4d0},
        {"preview/client.resources", 0x58}, {"preview/client.renderer", 0x50}, {"preview/client.shared", 0x10},
        {"preview/client.color_helper", 0x466af8}, {"preview/instance.recorded", 0x508},
        {"preview/app.target_renderer", 0x5a0}, {"preview/ui.bundle", 0xc8},
        {"preview/bundle.full", 0xd168}, {"preview/ui.resource_slot", 0xd0}, {"preview/resources.directory", 0x48},
        {"preview/resources.scene", 0x8d0}, {"preview/resources.post", 0x910}, {"preview/target.desc_flags", 0x1010001},
        {"preview/target.usage", 0x4c}, {"preview/options.valid", 0x8d0}, {"preview/options.snapshot_bytes", 0x8d4},
        {"preview/description.bytes", 0x8d0}, {"preview/description.guid_hash", 0x9e099cfc},
        {"preview/AnimationGuid.word0", 3630989050}, {"preview/AnimationGuid.word1", 1087625520},
        {"preview/AnimationGuid.word2", 2218057649}, {"preview/AnimationGuid.word3", 4094345734},
        {"preview/Gender0Guid.word0", 2235286725}, {"preview/Gender0Guid.word1", 1142342996},
        {"preview/Gender0Guid.word2", 705870261}, {"preview/Gender0Guid.word3", 3327747821},
        {"preview/Gender1Guid.word0", 1737837099}, {"preview/Gender1Guid.word1", 1256026999},
        {"preview/Gender1Guid.word2", 3930482611}, {"preview/Gender1Guid.word3", 3457634186},
    };
    static std::map<uintptr_t, std::pair<KilnMidFn, void*>> mids;
    static KilnClientState state{};
    static KilnClientApi client_api{};
    static KilnHooksApi hooks{};
    static KilnOwnerRetiringFn revoked = nullptr;
    static uint8_t* current_play = play.data();
    client_api.header = {sizeof client_api, 1};
    client_api.state = [](KilnClientState* out) -> KilnResult { *out = state; return KILN_OK; };
    hooks.header = {sizeof hooks, 2};
    hooks.subscribe_owner_retiring = [](KilnOwner, KilnOwnerRetiringFn fn, void*, KilnHandle* out) -> KilnResult {
        revoked = fn; *out = 91; return KILN_OK;
    };
    hooks.mid2 = [](KilnOwner, uintptr_t site, const KilnHookOrder*, KilnMidFn fn, void* user, KilnHandle* out) -> KilnResult {
        mids[site] = {fn, user}; *out = 100 + mids.size(); return KILN_OK;
    };
    hooks.revoke = [](KilnHandle) -> KilnResult { return KILN_OK; };
    KilnApi host{}; host.size = sizeof host;
    host.feature = [](KilnStr name) -> bool { return std::strcmp(name.ptr, "ui.character_preview_backend") == 0; };
    host.symbol = [](KilnStr name, uintptr_t* out) -> KilnResult {
        const auto it = symbols.find(std::string(name.ptr, name.len));
        *out = it == symbols.end() ? 0 : it->second;
        return *out ? KILN_OK : KILN_ERR_NOT_FOUND;
    };
    host.constant = [](KilnStr name, int64_t* out) -> KilnResult {
        const auto it = constants.find(std::string(name.ptr, name.len));
        if (it == constants.end()) return KILN_ERR_NOT_FOUND;
        *out = it->second;
        return KILN_OK;
    };
    host.on_world_thread = [](uint32_t kind) -> bool { return kind == KILN_WORLD_CLIENT; };
    host.world = [](uint32_t kind) -> uintptr_t { return kind == KILN_WORLD_CLIENT ? 1 : 0; };
    host.singleton = [](uintptr_t, KilnStr name) -> uintptr_t {
        return std::strcmp(name.ptr, "G38UiPlayData") == 0 ? reinterpret_cast<uintptr_t>(current_play) : 0;
    };
    host.service = [](KilnStr name, uint32_t) -> const void* {
        if (std::strcmp(name.ptr, KILN_CLIENT_SERVICE) == 0) return &client_api;
        if (std::strcmp(name.ptr, KILN_HOOKS_SERVICE) == 0) return &hooks;
        return nullptr;
    };
    kui::preview_ready(&host, 99);
    // the result site, the client teardown guard, RecordFrame's entry and RecordHook; never the shared predicate
    CHECK(mids.size() == 4 && mids.count(0x140388ef7) && mids.count(0x14084e7e6) && mids.count(0x140861990) && mids.count(0x140861f7f));
    const auto* api = kui::preview_table();
    KilnPreviewStatus status{}; status.size = sizeof status;
    CHECK(api->status(&status) == KILN_OK && status.installed == 0 && std::strcmp(status.detail, kNotDrawn) == 0);

    static uint8_t stack[0x200];
    const uintptr_t rbp = reinterpret_cast<uintptr_t>(stack) + 0x100;
    const uintptr_t context = 0xC0DE;
    std::memcpy(stack + 0x100 - 0x38, &context, 8);
    const auto mid = [](uintptr_t site, KilnRegisters& r) { mids[site].first(&r, mids[site].second); };
    const auto frame = [&](uintptr_t application, uintptr_t r14, uintptr_t frame_rbp) {
        KilnRegisters entry{};
        entry.rcx = application;
        mid(0x140861990, entry);
        KilnRegisters exit{};
        exit.r14 = r14; exit.rbp = frame_rbp;
        mid(0x140861f7f, exit);
        ++kui::presents;  // the engine presents after recording
    };
    const auto refresh = [&] { KilnRegisters r{}; mid(0x140388ef7, r); };  // the game's producer ran (forced)
    const uintptr_t a = addr(app), r14 = a + 0x34428;
    const auto total = [] { return game::calls.factory + game::calls.update + game::calls.render + game::calls.allocate +
                                   game::calls.release + game::calls.destroy; };

    // no handle: the hooks do nothing at all
    frame(a, r14, rbp);
    CHECK(total() == 0);
    state.size = sizeof state; state.session = KILN_SESSION_REMOTE; state.client_session = 4; state.local_player = 21; state.generation = 2;
    KilnHandle h = 0;
    CHECK(api->create(1, 320, 240, &h) == KILN_OK);
    // demand, but no producer refresh since the demand began: no fresh snapshot, so no instance and no render
    frame(a, r14, rbp);
    CHECK(total() == 0);
    refresh();
    // a hook call without its own entry capture, the wrong application, a null frame context: nothing
    { KilnRegisters exit{}; exit.r14 = r14; exit.rbp = rbp; mid(0x140861f7f, exit); }
    frame(a, r14 + 8, rbp);
    static uint8_t empty[0x200] = {};
    frame(a, r14, reinterpret_cast<uintptr_t>(empty) + 0x100);
    CHECK(total() == 0);
    // the first real frame: instance, slot 0 target, update + render with the borrowed context, publication
    frame(a, r14, rbp);
    CHECK(game::calls.factory == 1 && game::calls.allocate == 1 && game::calls.update == 1 && game::calls.render == 1);
    CHECK(game::calls.allocator == 0xA110C && game::calls.context == context && game::calls.optional == 0);
    uint64_t cfg[6] = {};
    std::memcpy(cfg, game::calls.config.data(), 0x30);
    CHECK(cfg[0] == 0x5E5 && cfg[1] == 0x2E2 && cfg[2] == 0x10 && cfg[3] == 0xC0102 && cfg[4] == 0 && (cfg[5] & 0xff) == 0);
    const auto& d = game::calls.descs.back();
    uint32_t w = 0, hh = 0, depth = 0, flags = 0;
    uint16_t usage = 0;
    std::memcpy(&w, d.data() + 4, 4); std::memcpy(&hh, d.data() + 8, 4); std::memcpy(&depth, d.data() + 0xc, 4);
    std::memcpy(&flags, d.data() + 0x10, 4); std::memcpy(&usage, d.data() + 0x16, 2);
    CHECK(d[0] == 0 && w == 320 && hh == 240 && depth == 1 && flags == 0x1010001 && d[0x14] == 1 && d[0x15] == 0x25 && usage == 0x4c);
    CHECK(std::all_of(d.begin() + 0x18, d.end(), [](uint8_t b) { return b == 0; }));
    Options o{};
    std::memcpy(o.data(), game::calls.options.data(), o.size());
    CHECK(o[0] == 0 && o[0x83f] == 0x3f && at<uint32_t>(o, 0x8c8) == 0x1234 && at<uint32_t>(o, 0x8cc) == 0x5678);
    CHECK(at<uint32_t>(o, 0x8b0) == 17 && at<uint32_t>(o, 0x8b4) == 23 && at<uint32_t>(o, 0x8b8) == 0x9e099cfc);
    CHECK(o[0x86c] == 0x5c && o[0x87c] == 0x9d && o[0x88c] == 0xfa && o[0x89c] == 0x2b && o[0x8d0] == 1);  // gender 1
    CHECK(at<float>(o, 0x840) == 1 && at<float>(o, 0x84c) == 4 && at<float>(o, 0x850) == 90 * d2r && at<float>(o, 0x85c + 8) == 320);
    CHECK(game::calls.now == 5000 && game::calls.elapsed == 16);
    KilnPreviewInfo i{}; i.size = sizeof i;
    CHECK(api->info(h, &i) == KILN_OK && i.state == KILN_PREVIEW_READY && i.frame != 0);
    PublishedTarget p;
    CHECK(kui::preview_published(h, &p) && p.slot == 0 && p.width == 320 && p.height == 240 && p.format == 0x25);
    CHECK(api->status(&status) == KILN_OK && status.installed == 0);  // still never advertised
    // two-slot rotation over the next frames, two targets in all
    put(client, 0x47d4c8, 5016);
    frame(a, r14, rbp);
    CHECK(game::calls.allocate == 2 && game::calls.render == 2 && game::calls.elapsed == 16);
    CHECK(kui::preview_published(h, &p) && p.slot == 1);
    frame(a, r14, rbp);
    CHECK(game::calls.allocate == 2 && game::calls.render == 3 && game::calls.rendered[2] == game::calls.rendered[0]);
    // resize: new targets now, the old ones only after two more engine frames
    CHECK(api->resize(h, 160, 120) == KILN_OK);
    frame(a, r14, rbp);
    CHECK(game::calls.allocate == 3 && game::calls.release == 0 && kui::preview_published(h, &p) && p.width == 160);
    frame(a, r14, rbp);
    frame(a, r14, rbp);
    CHECK(game::calls.release == 2 && game::calls.refs.size() == 2);
    // release: the hooks keep draining until the instance and its targets are gone, then do nothing again
    CHECK(api->release(h) == KILN_OK);
    frame(a, r14, rbp);
    CHECK(game::calls.destroy == 0);
    frame(a, r14, rbp);
    frame(a, r14, rbp);
    CHECK(game::calls.destroy == 1 && game::calls.destroyed_allocator == 0xA110C && game::calls.previews.empty() && game::calls.refs.empty());
    const unsigned quiet = total();
    frame(a, r14, rbp);
    CHECK(total() == quiet);
    // owner revocation frees the instance and its targets
    CHECK(api->create(2, 64, 64, &h) == KILN_OK);
    refresh();
    frame(a, r14, rbp);
    frame(a, r14, rbp);
    CHECK(game::calls.previews.size() == 1 && game::calls.refs.size() == 2);
    revoked(2, nullptr);
    frame(a, r14, rbp); frame(a, r14, rbp); frame(a, r14, rbp);
    CHECK(game::calls.previews.empty() && game::calls.refs.empty());
    // the client's shutdown: Kiln's instance of that client is destroyed at the guard, before the stock one
    CHECK(api->create(3, 64, 64, &h) == KILN_OK);
    refresh();
    frame(a, r14, rbp);
    CHECK(game::calls.previews.size() == 1);
    const unsigned destroys = game::calls.destroy;
    { KilnRegisters r{}; r.r14 = addr(client); mid(0x14084e7e6, r); }
    CHECK(game::calls.destroy == destroys + 1 && game::calls.previews.empty());
    CHECK(api->info(h, &i) == KILN_OK && i.state == KILN_PREVIEW_ENDED && i.reason == KILN_PREVIEW_BINDING_CHANGED);
    put(client, 0x466b00, 0);  // the stock preview is gone too
    frame(a, r14, rbp); frame(a, r14, rbp); frame(a, r14, rbp);
    CHECK(game::calls.refs.empty() && game::calls.destroy == destroys + 1);  // targets released, nothing destroyed twice
    CHECK(api->release(h) == KILN_OK);
    put(client, 0x466b00, 0x570C);
    // ImagePending can be false while the scene/model is still unresolved: a skipped Render is NOT a new frame.
    CHECK(api->create(8, 64, 64, &h) == KILN_OK);
    refresh();
    game::calls.skip_render = true;
    frame(a, r14, rbp);
    CHECK(api->info(h, &i) == KILN_OK && i.state == KILN_PREVIEW_WAITING && i.frame == 0);
    CHECK(!kui::preview_published(h, &p));
    game::calls.skip_render = false;
    frame(a, r14, rbp);
    CHECK(api->info(h, &i) == KILN_OK && i.state == KILN_PREVIEW_READY);
    const uint64_t recorded = i.frame;
    game::calls.skip_render = true;
    frame(a, r14, rbp);  // +0x508 still contains the previous success unless the wrapper resets it
    CHECK(api->info(h, &i) == KILN_OK && i.frame == recorded);
    CHECK(kui::preview_published(h, &p) && p.frame == recorded);
    game::calls.skip_render = false;
    CHECK(api->release(h) == KILN_OK);
    frame(a, r14, rbp); frame(a, r14, rbp); frame(a, r14, rbp);
    CHECK(game::calls.previews.empty() && game::calls.refs.empty());
    // a fault: that preview FAILS, the backend is off for the session, the game's frame goes on
    state.client_session = 5;
    CHECK(api->create(4, 64, 64, &h) == KILN_OK);
    KilnHandle other = 0;
    CHECK(api->create(5, 64, 64, &other) == KILN_OK);
    refresh();
    game::calls.fault_render = true;
    frame(a, r14, rbp);
    CHECK(api->info(h, &i) == KILN_OK && i.state == KILN_PREVIEW_FAILED && std::strstr(i.detail, "faulted"));
    CHECK(api->info(other, &i) == KILN_OK && i.state == KILN_PREVIEW_FAILED);
    CHECK(api->status(&status) == KILN_OK && status.installed == 0 && std::strstr(status.detail, "faulted"));
    game::calls.fault_render = false;
    KilnHandle after = 0;
    CHECK(api->create(6, 64, 64, &after) == KILN_OK && api->info(after, &i) == KILN_OK && i.state == KILN_PREVIEW_FAILED);
    const unsigned renders = game::calls.render, updates = game::calls.update, factories = game::calls.factory;
    refresh();
    frame(a, r14, rbp); frame(a, r14, rbp); frame(a, r14, rbp);
    CHECK(game::calls.render == renders && game::calls.update == updates && game::calls.factory == factories);
    CHECK(api->release(h) == KILN_OK && api->release(other) == KILN_OK && api->release(after) == KILN_OK);
    CHECK(kui::images.empty());
}

int main() {
    pure_rules();
    backend_contract();
    backend_zero_presents();
    backend_lifetime();
    backend_foreign_teardown();
    backend_publication();
    backend_fault();
    glue();
    std::printf("character_preview_backend_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
