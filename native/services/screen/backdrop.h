// SPDX-License-Identifier: MIT
// kiln.screen's backdrop, the part without Vulkan: who asks for it, with what, and how far it is faded in (kiln_screen.h "the backdrop").
// No Windows, no GPU, so a host test runs it (tests/test_backdrop.cpp). The GPU part is chain.cpp.
#pragma once
#include <cstdint>
#include <mutex>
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
    double now = 0;                            // compose's clock (seconds): the exposure levelling's frame times (chain.cpp)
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
};

}  // namespace kscreen
