// SPDX-License-Identifier: MIT
// kiln.screen's backdrop, the part without Vulkan: who asks for it, with what, and how far it is faded in (kiln_screen.h "the backdrop").
// No Windows, no GPU, so a host test runs it (tests/test_backdrop.cpp). The GPU part is chain.cpp.
#pragma once
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "services/kiln_screen.h"

namespace kscreen {

// What shaders/backdrop.hlsl's compose reads (its push constants gain, vignette and shape), in linear light.
struct GpuLook {
    float gain[4];      // rgb: the tint and the darkener multiplied together; w: saturation
    float vignette[4];  // rgb: the colour at the edges; a: how much
    float shape[4];     // x: where the vignette starts, y: how far to full; z, w: the soft clip's threshold and shoulder (blur only)
};

// One frame of the backdrop, for the pass. weight 0: nothing to draw.
struct BackdropFrame {
    uint32_t mode = KILN_SCREEN_BACKDROP_NONE;  // what was asked for: BLUR or DIM (the pass may draw BLUR as DIM)
    float weight = 0;                          // fade level x strength, 0..1
    GpuLook look{};
    double now = 0;    // the frame's time (compose's), for the blur's temporal smoothing and its exposure levelling's frame times
    uint64_t run = 0;  // which showing this is: a new one each time it fades in from nothing (the menu opens), 0 before the first
};

// The blur's temporal smoothing (since 0.2.0-dev.32.11): chain.cpp keeps last frame's blurred eighth and blends each new one into it, so
// that lightning or a flicker in the scene behind the menu becomes a slow drift. The default time constant, in seconds;
// kiln/config/screen.json "backdropSmoothing" changes it (false or 0: off, every frame its own blur as before).
constexpr float kBackdropSmoothSeconds = 0.6f;
// The configured time constant made safe: NaN reads as the default, the rest into 0..5 s.
float sanitize_smooth_seconds(float seconds);
// "backdropSmoothing" in screen.json's text with its white space removed: absent or true the default, false 0, a number its seconds
// (sanitized); anything else the default.
float smooth_seconds_from_config(const std::string& compact_json);

// The smoothing's blend factor, frame by frame: how much of this frame goes into the kept eighth. Frame-rate independent: 1 - exp(-dt /
// seconds) with dt the time since the last frame went in, so what is left of an old picture after a time T is exp(-T / seconds) at any
// frame rate. 1 (write over, nothing kept) for the first frame after reset, of a new showing (run), with the clock gone back, or with the
// smoothing off. Only the render thread.
class Settle {
public:
    float next(double now, uint64_t run, float seconds);
    void reset() { kept_ = false; }  // the kept eighth is gone or stale: new images, a frame drawn without the blur

private:
    bool kept_ = false;
    uint64_t run_ = 0;
    double last_ = 0;
};

// The game's frosted glass: highlights soft-clipped from 0.6 with a 0.4 shoulder before the blur (data/frosted-glass.json of the
// UI reference: RenderSystemResource.frostedGlass threshold 0.6, shoulder 0.4).
constexpr float kSoftClipThreshold = 0.6f;
constexpr float kSoftClipShoulder = 0.4f;

// The request's numbers made safe: NaN to the field's default, the rest into its range. The mode is checked by the caller.
KilnScreenBackdrop sanitize(const KilnScreenBackdrop& raw);
GpuLook to_gpu(const KilnScreenBackdrop& b);
// The soft clip of the blur, on the largest channel so that a colour keeps its hue: [threshold, inf) -> [threshold, threshold + shoulder).
float soft_clip_scale(float largest);

class Backdrop {
public:
    // false: a mode that is neither BLUR nor DIM, or a struct too small (nothing changes).
    bool ask(KilnOwner owner, const KilnScreenBackdrop& b);
    // true: the owner was asking. Immediate, with nobody else asking: gone from the next frame.
    bool let_go(KilnOwner owner, bool immediate);
    void clear();

    uint32_t owners() const;
    uint32_t asked_mode() const;  // NONE: nobody asks
    bool active() const;          // asked for, or still fading out
    float level() const;          // fade level x strength at the last compose

    // The render thread, once a frame. Moves the fade to `now` (seconds, any clock that only goes up). can_draw false (nothing built
    // yet): a backdrop that has not started waits, so that its fade in is seen whole. Returns frame.weight > 0.
    bool compose(double now, bool can_draw, BackdropFrame& frame);

private:
    struct Ask {
        KilnOwner owner;
        KilnScreenBackdrop b;
        uint64_t seq;
    };
    mutable std::mutex mu_;
    std::vector<Ask> asks_;
    uint64_t seq_ = 0;
    KilnScreenBackdrop current_ = kiln_screen_backdrop_defaults();  // the latest ask's, kept for the fade out
    float level_ = 0;      // the fade, 0..1
    float shown_ = 0;      // level_ x strength at the last compose
    bool started_ = false;
    double last_ = 0;
    uint64_t run_ = 0;  // BackdropFrame::run of the showing in progress
};

}  // namespace kscreen
