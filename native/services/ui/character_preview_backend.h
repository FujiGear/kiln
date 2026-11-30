// SPDX-License-Identifier: MIT
// kiln.preview's engine backend logic (kiln#167 step 2c), pure and host-testable: Kiln's own preview instance per live
// handle, its two engine targets, the options record it renders with and the fences that retire targets and
// instances. Every game call goes through `Engine` (character_preview.cpp: the client's functions under SEH; the host
// test: a fake). Nothing here reads game memory or keeps a borrowed game pointer beyond the application and client
// identities the instance was built from, which only select WHICH engine owner a later destroy/release may use.
// Static evidence: character_preview_sigdb_test.py (OPTIONS_LAYOUT, INSTRUCTIONS_2C) and r167b/r167c.
#pragma once
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <unordered_map>
#include <vector>
#include "character_preview_core.h"
#include "character_preview_inputs.h"

namespace kpreview {

// The 0x8d4-byte options snapshot Update/Render take: the stock description's payload (0x8d0) + validity byte +
// padding. Offsets are the stock description builder's stores (0x140bacd80, D = rbp+0x2f0) and Update's reads of its
// local copy (L = rbp+0x160); the static test checks every one.
struct OptionsLayout {
    static constexpr size_t prefix = 0x000, camera = 0x840, rect = 0x85c, scene = 0x86c, post = 0x87c, animation = 0x88c,
                            gender = 0x89c, flag0 = 0x8ac, flag1 = 0x8ad, hair = 0x8b0, beard = 0x8b4, hash = 0x8b8,
                            rotation = 0x8bc, optional_value = 0x8c0, optional_on = 0x8c4, prefix_mask = 0x8c8,
                            selection_mask = 0x8cc, valid = 0x8d0, bytes = 0x8d4;
};
static_assert(OptionsLayout::camera == kPrefixBytes && OptionsLayout::rect == OptionsLayout::camera + 7 * 4);
using Options = std::array<uint8_t, OptionsLayout::bytes>;
using Guid = std::array<uint8_t, 16>;

inline constexpr uint32_t kFramesInFlight = 2;  // the Vulkan backend's two frame slots (r167c section 3)
inline constexpr uint32_t kSlots = 2;           // one Kiln target per frame slot

// FbUiBundle.characterViews.equipmentBodyPartViews.full as the stock screen converts it (0x140b70e60+0x1f4..+0x28e):
// look-at x, y, z and distance as authored, then pitch, yaw and FOV times the engine's degrees-to-radians float.
struct Camera {
    float v[7] = {};
};
inline Camera camera_from_view(const float (&raw)[7], float degrees_to_radians) {
    Camera c;
    for (int n = 0; n != 7; ++n) c.v[n] = n < 4 ? raw[n] : raw[n] * degrees_to_radians;
    return c;
}
struct SceneRefs {
    Guid scene{}, post{};  // Game38ClientResources characterScenePlayer / characterScenePostProcessing (copied)
};
inline bool initialized(const Guid& g) {
    for (const auto b : g) if (b) return true;
    return false;
}
// Constant description inputs, read once from the build (.rdata) and checked against sigdb's statically proven values.
struct DescriptionConstants {
    Guid animation{}, gender0{}, gender1{};
    uint32_t hash = 0;
};

// 0x1402b1ab0: "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" -> Data1/Data2/Data3 little-endian, then eight bytes in order.
inline bool parse_engine_guid(const char* text, size_t length, Guid* out) {
    if (!text || !out || length < 36) return false;
    for (size_t n = 0; n != 36; ++n) {
        const char c = text[n];
        const bool dash = n == 8 || n == 13 || n == 18 || n == 23;
        if (dash ? c != '-' : !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    }
    const auto hex = [&](size_t at) {
        const auto v = [](char c) { return c <= '9' ? c - '0' : (c | 0x20) - 'a' + 10; };
        return static_cast<uint8_t>(v(text[at]) << 4 | v(text[at + 1]));
    };
    static constexpr size_t order[16] = {6, 4, 2, 0, 11, 9, 16, 14, 19, 21, 24, 26, 28, 30, 32, 34};
    for (size_t n = 0; n != 16; ++n) (*out)[n] = hex(order[n]);
    return true;
}
// 0x140223400: FNV-1a over the GUID's 16 bytes; the zero GUID hashes to 0.
inline uint32_t engine_guid_hash(const Guid& g) {
    if (!initialized(g)) return 0;
    uint32_t h = 2166136261u;
    for (const auto b : g) h = (h ^ b) * 16777619u;
    return h;
}

// 0x140861990+0x3e8..+0x43f: the engine's saturating time difference (INT64_MAX / INT64_MIN are +/- infinity).
inline int64_t elapsed_time(int64_t now, int64_t previous) {
    constexpr int64_t inf = INT64_MAX, ninf = INT64_MIN;
    if (now == inf) return previous == inf ? 0 : inf;
    if (now == ninf) return previous == ninf ? 0 : ninf;
    if (previous == inf) return ninf;
    if (previous == ninf) return inf;
    return static_cast<int64_t>(static_cast<uint64_t>(now) - static_cast<uint64_t>(previous));
}

// The stock description's tail (r167c section 1) over Kiln's own inputs. Zero-initialized: padding is never stale.
inline void build_options(Options& o, const Inputs& in, const Camera& camera, const SceneRefs& refs,
                          const DescriptionConstants& k, float rotation, uint32_t width, uint32_t height) {
    using L = OptionsLayout;
    o.fill(0);
    const auto put = [&](size_t at, const void* p, size_t n) { std::memcpy(o.data() + at, p, n); };
    put(L::prefix, in.prefix.data(), kPrefixBytes);
    put(L::camera, camera.v, sizeof camera.v);
    const float rect[4] = {0.0f, 0.0f, static_cast<float>(width), static_cast<float>(height)};  // unused by Update/Render
    put(L::rect, rect, sizeof rect);
    put(L::scene, refs.scene.data(), 16);
    put(L::post, refs.post.data(), 16);
    put(L::animation, k.animation.data(), 16);
    if (in.gender == 0) put(L::gender, k.gender0.data(), 16);
    else if (in.gender == 1) put(L::gender, k.gender1.data(), 16);  // any other value: the zero GUID, as stock
    o[L::flag0] = 0;
    o[L::flag1] = 1;
    put(L::hair, &in.hair_color, 4);
    put(L::beard, &in.beard_color, 4);
    put(L::hash, &k.hash, 4);
    put(L::rotation, &rotation, 4);
    o[L::optional_on] = 0;  // +0x8c0 stays an unused optional float
    put(L::prefix_mask, &in.prefix_mask, 4);
    put(L::selection_mask, &in.selection_mask, 4);
    o[L::valid] = 1;
}

// Fences: a target used while the engine records frame E (Kiln's epoch: RecordHook calls with a live frame context)
// is complete once the engine began frame E + 2, because beginning a frame waits for its slot's previous frame
// (0x140fc8a50 -> 0x14101d280; begin precedes recording in 0x14090e0a0). Presents (Kiln's present hook) must ALSO
// show two more frames: a second recording in one engine frame cannot age a fence by epoch alone, and an extra
// presenter (frame generation) cannot age it by presents alone. Zero is a valid present origin, never a bypass.
struct FrameClock {
    uint32_t epoch = 0;     // >= 1 once the hook ran
    uint32_t presents = 0;  // vk_presents() at that time, including before the first present
};
inline uint64_t fence_of(const FrameClock& c) { return static_cast<uint64_t>(c.epoch) << 32 | c.presents; }
inline bool fence_done(uint64_t fence, const FrameClock& now) {
    if (!fence) return true;
    const auto epoch = static_cast<uint32_t>(fence >> 32), presents = static_cast<uint32_t>(fence);
    if (static_cast<int32_t>(now.epoch - epoch) < static_cast<int32_t>(kFramesInFlight)) return false;
    if (static_cast<int32_t>(now.presents - presents) < static_cast<int32_t>(kFramesInFlight)) return false;
    return true;
}

enum class Call : uint8_t { ok, failed, faulted };

// The game's operations. Each returns faulted when its SEH guard caught a fault (the backend is then off for the
// session and that resource is abandoned, never touched again); failed is the engine's own refusal.
struct Engine {
    virtual ~Engine() = default;
    virtual Call create(uintptr_t client, uintptr_t* preview) = 0;            // 0x140241cc0 with C's stock config
    virtual Call destroy(uintptr_t client, uintptr_t preview) = 0;            // 0x140242440([C], preview)
    virtual Call allocate(uintptr_t app, uint32_t width, uint32_t height, ImageRef* out) = 0;  // 0x14102cc50
    virtual Call release(uintptr_t app, ImageRef* ref) = 0;                   // 0x14102ed30 (clears ref)
    virtual Call update(uintptr_t preview, const Options& options, int64_t now, int64_t elapsed) = 0;  // 0x140243ed0
    // ok only when this call's inner recording completed; failed while scene/model resources are unresolved.
    virtual Call render(uintptr_t preview, const ImageRef& target, uintptr_t context, const Options& options) = 0;
    // the stock publication check: failed while ImagePending(&target); ok fills the live width/height/format
    virtual Call published(const ImageRef& target, PublishedTarget* out) = 0;
};

// What the hook saw this frame. client is set only while C's stock preview lives ([C+0x466b00] != 0); ready adds the
// stock local branch's [C+0x188] and [C+0x47d4e0]; inputs means a fresh snapshot, the camera and both scene references.
struct FrameState {
    uintptr_t app = 0, client = 0, context = 0;
    bool ready = false, inputs = false;
    int64_t now = 0, previous = 0;
    FrameClock clock;
    Inputs in;
    Camera camera;
    SceneRefs refs;
};

class Backend final : public PreviewBackend {
    struct Target {
        ImageRef ref;
        uintptr_t app = 0;
        uint32_t width = 0, height = 0;
        uint64_t fence = 0;
    };
    struct Instance {
        uintptr_t client = 0, preview = 0;
        uint32_t width = 0, height = 0, next = 0;
        uint64_t slot[kSlots] = {};
        int64_t last = 0;
        bool clock = false, destroyed = false;
        float rotation = 0.0f;  // stock S+0xf4 starts at 0
    };
    Engine& engine_;
    DescriptionConstants k_;
    FrameState frame_;
    bool in_frame_ = false, disabled_ = false;
    char fault_[128] = {};
    bool fault_new_ = false;
    uint64_t next_ = 0;
    std::unordered_map<uint64_t, Instance> instances_;
    std::unordered_map<uint64_t, Target> targets_;
    Options options_{};

    void fault(const char* what) {
        if (!fault_new_ && !*fault_) {
            std::snprintf(fault_, sizeof fault_, "the character preview backend faulted in %s and is off for this session", what);
            fault_new_ = true;
        }
        disabled_ = true;
    }
    ProducedFrame& failed(ProducedFrame& r, const char* what) {
        fault(what);
        r.state = KILN_PREVIEW_FAILED;
        r.fatal = true;
        r.detail = fault_;
        return r;
    }
    uint64_t new_target(uintptr_t app, uint32_t w, uint32_t h, const ImageRef& ref) {
        const uint64_t id = ++next_;
        targets_[id] = Target{ref, app, w, h, 0};
        return id;
    }

public:
    Backend(Engine& engine, const DescriptionConstants& k) : engine_(engine), k_(k) {}
    void begin_frame(const FrameState& f) { frame_ = f; in_frame_ = true; }
    void end_frame() { frame_ = FrameState{}; in_frame_ = false; }
    bool disabled() const { return disabled_; }
    // A new fault's text, once (the glue logs it and turns the core off).
    bool take_fault(char (&out)[128]) {
        if (!fault_new_) return false;
        fault_new_ = false;
        std::snprintf(out, sizeof out, "%s", fault_);
        return true;
    }
    size_t instances() const { return instances_.size(); }
    size_t targets() const { return targets_.size(); }
    size_t live_engine_previews() const {
        size_t n = 0;
        for (const auto& [id, i] : instances_) n += !i.destroyed;
        return n;
    }

    // The client's shutdown is about to destroy its own preview and the shared services Kiln's instances borrow:
    // destroy every engine preview built from this client NOW (the engine's own destroy point). A different client
    // means its shutdown was missed: abandon that instance now, before its numeric client address can be reused. The
    // caller ended every handle; application-owned targets still retire through their fences.
    void teardown(uintptr_t client) {
        for (auto& [id, i] : instances_) {
            if (i.destroyed) continue;
            if (i.client == client && engine_.destroy(client, i.preview) == Call::faulted)
                fault("destroying a preview instance at the client's shutdown");
            i.destroyed = true;  // destroyed, foreign or faulted and abandoned: never touched again
        }
    }

    KilnResult create_instance(uint32_t width, uint32_t height, uint64_t, uint32_t, uint64_t& out) override {
        out = 0;
        if (disabled_ || !in_frame_ || !frame_.ready || !frame_.client) return KILN_ERR_UNAVAILABLE;
        uintptr_t preview = 0;
        const Call c = engine_.create(frame_.client, &preview);
        if (c == Call::faulted) return fault("creating a preview instance"), KILN_ERR_INTERNAL;
        if (c != Call::ok || !preview) return KILN_ERR_UNAVAILABLE;
        Instance i;
        i.client = frame_.client; i.preview = preview; i.width = width; i.height = height;
        out = ++next_;
        instances_[out] = i;
        return KILN_OK;
    }
    // At drain, after the instance's last fence: its targets go back, then its engine preview (unless the client's
    // teardown already destroyed it). Another client means the teardown guard missed it: abandoned, never destroyed
    // through a foreign owner. No client this frame: try again later.
    bool destroy_instance(uint64_t id) override {
        auto it = instances_.find(id);
        if (it == instances_.end()) return true;
        Instance& i = it->second;
        for (auto& s : i.slot) {
            if (s && !release_target(s)) return false;
            s = 0;
        }
        if (!i.destroyed) {
            if (!frame_.client) return false;
            if (frame_.client == i.client && engine_.destroy(i.client, i.preview) == Call::faulted)
                fault("destroying a preview instance");
        }
        instances_.erase(it);
        return true;
    }
    // Resize = new targets: the current ones retire through the core with their own fences.
    KilnResult set_size(uint64_t id, uint32_t width, uint32_t height, std::vector<Retiring>& retire) override {
        auto it = instances_.find(id);
        if (it == instances_.end()) return KILN_ERR_NOT_FOUND;
        Instance& i = it->second;
        for (auto& s : i.slot) {
            if (s) retire.push_back({s, targets_[s].fence});
            s = 0;
        }
        i.width = width; i.height = height; i.next = 0;
        return KILN_OK;
    }
    bool release_target(uint64_t id) override {
        auto it = targets_.find(id);
        if (it == targets_.end()) return true;
        if (!frame_.app) return false;
        if (frame_.app == it->second.app && engine_.release(it->second.app, &it->second.ref) == Call::faulted)
            fault("releasing a preview target");  // another application object: abandoned, never a foreign owner
        targets_.erase(it);
        return true;
    }
    bool retire_done(uint64_t fence) override { return fence_done(fence, frame_.clock); }

    ProducedFrame produce(uint64_t id, uint64_t) override {
        ProducedFrame r;
        auto it = instances_.find(id);
        if (it == instances_.end() || disabled_) {
            r.state = KILN_PREVIEW_FAILED;
            r.detail = !disabled_ ? "the preview instance is gone" : *fault_ ? fault_ : "the character preview backend is off for this session";
            return r;
        }
        Instance& i = it->second;
        if (!in_frame_ || !frame_.inputs || !frame_.context || frame_.client != i.client || i.destroyed) {
            r.skipped = true;  // nothing recorded this frame
            return r;
        }
        uint64_t& slot = i.slot[i.next];
        if (slot && !fence_done(targets_[slot].fence, frame_.clock)) {
            r.skipped = true;  // this slot's previous frame may still be in flight
            return r;
        }
        if (!slot) {
            ImageRef ref;
            const Call c = engine_.allocate(frame_.app, i.width, i.height, &ref);
            if (c == Call::faulted) return failed(r, "allocating a preview target");
            if (c != Call::ok || !ref.lo) {
                r.state = KILN_PREVIEW_FAILED;
                r.detail = "the character preview target could not be allocated";
                return r;
            }
            slot = new_target(frame_.app, i.width, i.height, ref);
        }
        Target& t = targets_[slot];
        build_options(options_, frame_.in, frame_.camera, frame_.refs, k_, i.rotation, i.width, i.height);
        const int64_t elapsed = elapsed_time(frame_.now, i.clock ? i.last : frame_.previous);
        i.last = frame_.now;
        i.clock = true;
        // From here the target is (or may be) in this frame's commands, whatever the outcome.
        t.fence = fence_of(frame_.clock);
        r.fence = t.fence;
        const Call updated = engine_.update(i.preview, options_, frame_.now, elapsed);
        const Call rendered = updated == Call::ok ? engine_.render(i.preview, t.ref, frame_.context, options_) : updated;
        if (rendered == Call::faulted) {
            // The instance and its targets are abandoned (a half-recorded engine object is never touched again).
            for (auto& s : i.slot) { targets_.erase(s); s = 0; }
            i.destroyed = true;
            return failed(r, "recording a preview frame");
        }
        const uint32_t used = i.next;
        i.next = (i.next + 1) % kSlots;
        if (rendered != Call::ok) {
            r.detail = "waiting for the character preview's scene and model resources";
            return r;  // an allocated target is not evidence that this frame was recorded
        }
        PublishedTarget p;
        const Call c = engine_.published(t.ref, &p);
        if (c == Call::faulted) return failed(r, "reading a preview target");
        if (c == Call::ok) {
            p.ref = t.ref;
            p.slot = used;
            r.published = true;
            r.record = p;
            r.state = KILN_PREVIEW_READY;
        } else {
            r.state = KILN_PREVIEW_WAITING;
        }
        return r;
    }
};
} // namespace kpreview
