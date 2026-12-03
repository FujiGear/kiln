// SPDX-License-Identifier: MIT
// kiln.render v6's render textures, the pure core (render_texture_core.h): limits and refusals, the capture schedule and
// its budgets, frame confirmation, the ends (release, owner, world, device), the capability row, read-back conversion.
// Linux host only: no game, GPU or Wine.
#include <cstdio>
#include <cstring>
#include <vector>
#include "../render_texture_core.h"

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

namespace {
KilnHandle g_next = 1000, g_image = 5000;
bool g_images_full = false;
auto make_image = [](uint32_t, uint32_t) -> KilnHandle { return g_images_full ? 0 : ++g_image; };

krtex::Backend drawing() {
    krtex::Backend b;
    b.overlay = 1;
    b.swapchain = true;
    b.format = VK_FORMAT_B8G8R8A8_SRGB;
    b.colorspace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    return b;
}
KilnRenderCapture once(uint32_t flags = 0) {
    KilnRenderCapture c{};
    c.size = sizeof c;
    c.flags = flags;
    return c;
}
KilnRenderTextureInfo info_of(krtex::Core& core, KilnHandle h) {
    KilnRenderTextureInfo i{};
    i.size = sizeof i;
    core.info(h, &i, [](const krtex::Texture&) { return true; });
    return i;
}
KilnHandle make(krtex::Core& core, KilnOwner owner, uint32_t w, uint32_t h, const krtex::Backend& b, uint32_t session = 1) {
    const KilnHandle handle = ++g_next;
    CHECK(core.create(handle, owner, w, h, session, b, make_image) == KILN_OK);
    return handle;
}
// records the planned jobs into frame `serial` and confirms it
void run_frame(krtex::Core& core, uint64_t serial, uint64_t now, bool submitted = true) {
    for (const krtex::Job& j : core.plan(now))
        core.recorded(j.handle, serial, serial, now, VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR, false, j.pixels);
    core.frame_end(serial, submitted, now);
}
}  // namespace

static void limits_and_refusals() {
    krtex::Core core;
    const krtex::Backend b = drawing();
    std::vector<KilnHandle> mine;
    for (uint32_t i = 0; i < krtex::kOwnerTextures; ++i) mine.push_back(make(core, 7, 64, 64, b));
    CHECK(info_of(core, mine[0]).state == KILN_RENDER_TEXTURE_WAITING);
    const KilnHandle over = make(core, 7, 64, 64, b);
    CHECK(info_of(core, over).state == KILN_RENDER_TEXTURE_FAILED && info_of(core, over).reason == KILN_RENDER_TEXTURE_OWNER_LIMIT);
    // 128 MiB a mod: two 4096x2048 textures (64 MiB each at 8 bytes a pixel) fit, a third does not
    CHECK(info_of(core, make(core, 8, 4096, 2048, b)).state == KILN_RENDER_TEXTURE_WAITING);
    CHECK(info_of(core, make(core, 8, 4096, 2048, b)).state == KILN_RENDER_TEXTURE_WAITING);
    CHECK(info_of(core, make(core, 8, 16, 16, b)).reason == KILN_RENDER_TEXTURE_MEMORY_LIMIT);
    g_images_full = true;
    CHECK(info_of(core, make(core, 9, 16, 16, b)).reason == KILN_RENDER_TEXTURE_IMAGE_LIMIT);
    g_images_full = false;
    // 64 in all
    for (KilnOwner o = 20; o < 24; ++o)
        for (uint32_t i = 0; i < krtex::kOwnerTextures; ++i) make(core, o, 8, 8, b);
    CHECK(info_of(core, make(core, 30, 8, 8, b)).reason == KILN_RENDER_TEXTURE_TOTAL_LIMIT);
    // invalid sizes are argument errors, not records
    CHECK(core.create(++g_next, 7, 0, 8, 1, b, make_image) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(core.create(++g_next, 7, 4097, 8, 1, b, make_image) == KILN_ERR_INVALID_ARGUMENT);
    // a server and an overlay that is off: UNAVAILABLE records with the reason
    krtex::Backend server = b;
    server.client = false;
    krtex::Core other;
    const KilnHandle s = make(other, 7, 8, 8, server);
    CHECK(info_of(other, s).state == KILN_RENDER_TEXTURE_UNAVAILABLE && info_of(other, s).reason == KILN_RENDER_TEXTURE_NO_BACKEND);
    krtex::Backend off = b;
    off.overlay = 2;
    std::snprintf(off.overlay_why, sizeof off.overlay_why, "it faulted");
    const KilnHandle o = make(other, 7, 8, 8, off);
    CHECK(info_of(other, o).reason == KILN_RENDER_TEXTURE_OVERLAY_OFF && std::strstr(info_of(other, o).detail, "it faulted"));
    KilnRenderCapture c = once();
    CHECK(other.capture(o, &c, 0, off) == KILN_ERR_UNAVAILABLE && info_of(other, o).refusal == KILN_RENDER_TEXTURE_OVERLAY_OFF);
}

static void capture_requests() {
    krtex::Core core;
    krtex::Backend b = drawing();
    const KilnHandle t = make(core, 7, 256, 128, b);
    KilnRenderCapture c = once();
    c.size = 16;
    CHECK(core.capture(t, &c, 0, b) == KILN_ERR_INVALID_ARGUMENT);
    c = once(0x80);
    CHECK(core.capture(t, &c, 0, b) == KILN_ERR_INVALID_ARGUMENT);
    c = once();
    c.reserved = 1;
    CHECK(core.capture(t, &c, 0, b) == KILN_ERR_INVALID_ARGUMENT);
    c = once();
    c.x0 = 0.5f, c.x1 = 0.4f, c.y1 = 1;
    CHECK(core.capture(t, &c, 0, b) == KILN_ERR_INVALID_ARGUMENT);
    c = once(KILN_RENDER_CAPTURE_REPEAT);
    c.interval_ms = 5;
    CHECK(core.capture(t, &c, 0, b) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(core.capture(999, &c, 0, b) == KILN_ERR_NOT_FOUND);
    // an unreadable swapchain refuses with its reason
    b.readable = false;
    c = once();
    CHECK(core.capture(t, &c, 0, b) == KILN_ERR_UNAVAILABLE && info_of(core, t).refusal == KILN_RENDER_TEXTURE_UNREADABLE);
    b.readable = true;
    // a capture, confirmed by a submitted frame: READY with the frame's format
    CHECK(core.capture(t, &c, 100, b) == KILN_OK && core.next_due() == 100);
    CHECK(info_of(core, t).flags & KILN_RENDER_TEXTURE_PENDING);
    run_frame(core, 1, 100, false);  // not submitted: it waits for the next frame
    CHECK(info_of(core, t).state == KILN_RENDER_TEXTURE_WAITING && core.any_due(100));
    run_frame(core, 2, 101);
    KilnRenderTextureInfo i = info_of(core, t);
    CHECK(i.state == KILN_RENDER_TEXTURE_READY && i.captures == 1 && i.format == VK_FORMAT_B8G8R8A8_SRGB && i.frame == 2);
    CHECK(!(i.flags & KILN_RENDER_TEXTURE_PENDING) && core.next_due() == UINT64_MAX);
    // repeating: due again interval_ms later; STOP ends it
    c = once(KILN_RENDER_CAPTURE_REPEAT);
    c.interval_ms = 50;
    CHECK(core.capture(t, &c, 200, b) == KILN_OK);
    run_frame(core, 3, 200);
    CHECK(core.next_due() == 250 && !core.any_due(249) && core.any_due(250));
    CHECK(info_of(core, t).flags & KILN_RENDER_TEXTURE_REPEATING);
    c = once(KILN_RENDER_CAPTURE_STOP);
    CHECK(core.capture(t, &c, 260, b) == KILN_OK && core.next_due() == UINT64_MAX);
    // the picture's format changes (HDR on): it waits for a new capture
    core.picture(VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT);
    CHECK(info_of(core, t).state == KILN_RENDER_TEXTURE_WAITING && info_of(core, t).reason == KILN_RENDER_TEXTURE_PICTURE_CHANGED);
    // read-back counts against the memory budget: a 4096x4096 texture (128 MiB) cannot add its read-back copy
    const KilnHandle big = make(core, 8, 4096, 4096, b);
    c = once(KILN_RENDER_CAPTURE_READBACK);
    CHECK(core.capture(big, &c, 0, b) == KILN_ERR_UNAVAILABLE && info_of(core, big).refusal == KILN_RENDER_TEXTURE_MEMORY_LIMIT);
}

static void budget() {
    krtex::Core core;
    const krtex::Backend b = drawing();
    KilnRenderCapture c = once();
    std::vector<KilnHandle> small;
    for (int i = 0; i < 6; ++i) {
        small.push_back(make(core, 7, 64, 64, b));
        CHECK(core.capture(small.back(), &c, 10 + i, b) == KILN_OK);
    }
    std::vector<krtex::Job> jobs = core.plan(20);
    CHECK(jobs.size() == krtex::kFrameCaptures && jobs[0].handle == small[0] && jobs[3].handle == small[3]);  // oldest first
    for (const auto& j : jobs) core.recorded(j.handle, 1, 1, 20, b.format, b.colorspace, false, false);
    core.frame_end(1, true, 20);
    jobs = core.plan(21);
    CHECK(jobs.size() == 2 && jobs[0].handle == small[4]);
    // one 4K-sized capture fills a frame: it goes alone, the next waits
    krtex::Core big;
    const KilnHandle a = make(big, 7, 3840, 2160, b), d = make(big, 8, 64, 64, b);
    CHECK(big.capture(a, &c, 0, b) == KILN_OK && big.capture(d, &c, 1, b) == KILN_OK);
    jobs = big.plan(2);
    CHECK(jobs.size() == 1 && jobs[0].handle == a);
    KilnRenderTextureStatus st{};
    st.size = sizeof st;
    CHECK(big.status(&st, b, 0) == KILN_OK && st.deferred == 1 && st.live == 2 && st.pending == 2 && st.available == 1);
    // the second's budget (30 1080p pictures): the 31st full-HD capture within a second waits
    krtex::Core second;
    const KilnHandle hd = make(second, 7, 1920, 1080, b);
    KilnRenderCapture r = once(KILN_RENDER_CAPTURE_REPEAT);
    r.interval_ms = 16;
    CHECK(second.capture(hd, &r, 0, b) == KILN_OK);
    uint64_t now = 0;
    int taken = 0;
    for (int f = 1; f <= 62; ++f, now += 16) {
        if (now >= 1000) break;
        for (const auto& j : second.plan(now)) {
            second.recorded(j.handle, f, f, now, b.format, b.colorspace, false, false);
            ++taken;
        }
        second.frame_end(f, true, now);
    }
    CHECK(taken == 30);
    // first come, first served: one mod's 16 repeating 512x512 captures keep the second's budget full, and another mod's
    // full-HD capture asked then still goes within about a second (younger captures never take the room it waits for)
    krtex::Core fair;
    KilnRenderCapture every = once(KILN_RENDER_CAPTURE_REPEAT);
    every.interval_ms = 16;
    for (int i = 0; i < 16; ++i) CHECK(fair.capture(make(fair, 7, 512, 512, b), &every, 0, b) == KILN_OK);
    const KilnHandle late = make(fair, 8, 1920, 1080, b);
    uint64_t late_at = 0;
    now = 0;
    for (int f = 1; f <= 250 && !late_at; ++f, now += 16) {
        if (now == 1600) CHECK(fair.capture(late, &c, now, b) == KILN_OK);
        for (const auto& j : fair.plan(now)) {
            fair.recorded(j.handle, f, f, now, b.format, b.colorspace, false, false);
            if (j.handle == late) late_at = now;
        }
        fair.frame_end(f, true, now);
    }
    CHECK(late_at >= 1600 && late_at <= 2600);
}

static void ends() {
    krtex::Core core;
    const krtex::Backend b = drawing();
    int gpu_a = 0, gpu_b = 0;
    const KilnHandle menu = make(core, 7, 8, 8, b, 0);  // made at the main menu: joins the next world
    const KilnHandle w1 = make(core, 7, 8, 8, b, 1);
    const KilnHandle other = make(core, 9, 8, 8, b, 1);
    core.find(w1)->gpu = &gpu_a;
    core.find(other)->gpu = &gpu_b;
    std::vector<krtex::Retired> out;
    // world 2 starts: world 1's textures end with their GPU records and images; the menu's joins world 2
    core.world(2, true, out);
    CHECK(info_of(core, w1).state == KILN_RENDER_TEXTURE_ENDED && info_of(core, w1).reason == KILN_RENDER_TEXTURE_WORLD);
    CHECK(out.size() == 2 && core.find(menu)->session == 2 && core.find(menu)->live());
    CHECK(!core.by_image(core.find(w1)->image) && core.find(w1)->image == 0);
    out.clear();
    core.world(2, false, out);  // world 2 stops
    CHECK(info_of(core, menu).reason == KILN_RENDER_TEXTURE_WORLD && out.size() == 1);
    // the owner retires: its textures end, then are forgotten
    out.clear();
    const KilnHandle t = make(core, 11, 8, 8, b, 3);
    CHECK(core.by_image(core.find(t)->image) == core.find(t));
    core.end_owner(11, KILN_RENDER_TEXTURE_OWNER, false, out);
    CHECK(info_of(core, t).state == KILN_RENDER_TEXTURE_ENDED && info_of(core, t).reason == KILN_RENDER_TEXTURE_OWNER && out.size() == 1);
    core.end_owner(11, KILN_RENDER_TEXTURE_OWNER, true, out);
    CHECK(!core.find(t));
    // release is idempotent; an ended texture refuses captures with its end reason
    out.clear();
    const KilnHandle r = make(core, 12, 8, 8, b, 3);
    CHECK(core.release(r, out) == KILN_OK && core.release(r, out) == KILN_OK && out.size() == 1);
    KilnRenderCapture c = once();
    CHECK(core.capture(r, &c, 0, b) == KILN_ERR_UNAVAILABLE && info_of(core, r).refusal == KILN_RENDER_TEXTURE_RELEASED);
    CHECK(core.release(424242, out) == KILN_ERR_NOT_FOUND);
    // a device that goes: only the textures with a GPU record on it
    out.clear();
    const KilnHandle x = make(core, 12, 8, 8, b, 3), y = make(core, 12, 8, 8, b, 3);
    int dev = 0;
    core.find(x)->gpu = &dev;
    core.end_gpu([&](void* g) { return g == &dev; }, "device lost", out);
    CHECK(info_of(core, x).reason == KILN_RENDER_TEXTURE_DEVICE && core.find(y)->live() && out.size() == 1 && out[0].gpu == &dev);
}

static void capability() {
    krtex::Backend b;
    CHECK(krtex::capability_row(b).state == KILN_CAP_PENDING);
    b.overlay = 1;
    CHECK(krtex::capability_row(b).state == KILN_CAP_AVAILABLE);
    b.swapchain = true;
    b.blittable = false;
    CHECK(krtex::capability_row(b).state == KILN_CAP_UNAVAILABLE && krtex::capability_row(b).reason == KILN_CAP_REASON_FAULTED);
    b.client = false;
    CHECK(krtex::capability_row(b).reason == KILN_CAP_REASON_WRONG_SIDE);
}

static void conversion_and_rect() {
    int32_t r[4];
    CHECK(krtex::source_rect(0, 0, 1, 1, 1920, 1080, r) && r[0] == 0 && r[2] == 1920 && r[3] == 1080);
    CHECK(krtex::source_rect(0.25f, 0.5f, 0.75f, 1, 100, 10, r) && r[0] == 25 && r[1] == 5 && r[2] == 75 && r[3] == 10);
    CHECK(!krtex::source_rect(0.5f, 0, 0.5001f, 1, 100, 100, r));  // nothing left at this size
    uint8_t out[8];
    const uint8_t bgra[8] = {10, 20, 30, 0, 1, 2, 3, 4};
    CHECK(krtex::to_rgba8(VK_FORMAT_B8G8R8A8_SRGB, 0, bgra, 8, 2, 1, out));
    CHECK(out[0] == 30 && out[1] == 20 && out[2] == 10 && out[3] == 255 && out[4] == 3 && out[7] == 255);
    // HDR10: PQ code for 203 cd/m² (SDR white, ~0.5807) reads white, PQ 0 black, the top clips to white
    const auto pq = [](uint32_t r10, uint32_t g10, uint32_t b10) { return r10 | (g10 << 10) | (b10 << 20) | (3u << 30); };
    const uint32_t px[3] = {pq(594, 594, 594), pq(0, 0, 0), pq(1023, 1023, 1023)};
    uint8_t hdr[12];
    CHECK(krtex::to_rgba8(VK_FORMAT_A2B10G10R10_UNORM_PACK32, VK_COLOR_SPACE_HDR10_ST2084_EXT, reinterpret_cast<const uint8_t*>(px), 12, 3, 1, hdr));
    CHECK(hdr[0] >= 250 && hdr[1] >= 250 && hdr[2] >= 250 && hdr[4] == 0 && hdr[8] == 255);
    // scRGB: 1.0 is 80 cd/m², under SDR white
    const uint16_t one = 0x3c00, half_px[4] = {one, one, one, one};
    CHECK(krtex::to_rgba8(VK_FORMAT_R16G16B16A16_SFLOAT, VK_COLOR_SPACE_EXTENDED_SRGB_LINEAR_EXT, reinterpret_cast<const uint8_t*>(half_px), 8, 1, 1, out));
    CHECK(out[0] == krtex::encode_srgb(80.0f / 203.0f) && out[0] > 100 && out[0] < 200);
    CHECK(!krtex::to_rgba8(VK_FORMAT_R8G8B8_UNORM, 0, bgra, 8, 2, 1, out));
}

int main() {
    limits_and_refusals();
    capture_requests();
    budget();
    ends();
    capability();
    conversion_and_rect();
    std::printf("render_texture_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
