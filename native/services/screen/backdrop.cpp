// SPDX-License-Identifier: MIT
#include "backdrop.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "core.h"

namespace kscreen {
namespace {

float safe(float v, float fallback, float lo, float hi) {
    if (!std::isfinite(v)) return fallback;
    return std::clamp(v, lo, hi);
}

void safe_colour(float (&c)[4], const float (&fallback)[4]) {
    for (int i = 0; i < 4; ++i) c[i] = safe(c[i], fallback[i], 0.0f, 1.0f);
}

}  // namespace

KilnScreenBackdrop sanitize(const KilnScreenBackdrop& raw) {
    const KilnScreenBackdrop d = kiln_screen_backdrop_defaults();
    KilnScreenBackdrop b = raw;
    b.size = sizeof b;
    b.strength = safe(b.strength, d.strength, 0, 1);
    b.fade_in = safe(b.fade_in, d.fade_in, 0, 10);
    b.fade_out = safe(b.fade_out, d.fade_out, 0, 10);
    b.saturation = safe(b.saturation, d.saturation, 0, 4);
    safe_colour(b.tint, d.tint);
    safe_colour(b.darken, d.darken);
    safe_colour(b.vignette, d.vignette);
    b.vignette_radius = safe(b.vignette_radius, d.vignette_radius, 0, 1);
    b.vignette_softness = safe(b.vignette_softness, d.vignette_softness, 0.001f, 2);
    return b;
}

GpuLook to_gpu(const KilnScreenBackdrop& b) {
    GpuLook g{};
    for (int i = 0; i < 3; ++i) {
        // both multiply in linear light, each by its amount
        const float tint = 1.0f + (srgb_to_linear(b.tint[i]) - 1.0f) * b.tint[3];
        const float darken = 1.0f + (srgb_to_linear(b.darken[i]) - 1.0f) * b.darken[3];
        g.gain[i] = tint * darken;
        g.vignette[i] = srgb_to_linear(b.vignette[i]);
    }
    g.gain[3] = b.saturation;
    g.vignette[3] = b.vignette[3];
    g.shape[0] = b.vignette_radius;
    g.shape[1] = b.vignette_softness;
    g.shape[2] = kSoftClipThreshold;
    g.shape[3] = kSoftClipShoulder;
    return g;
}

float soft_clip_scale(float m) {
    if (!(m > kSoftClipThreshold)) return 1.0f;
    const float over = m - kSoftClipThreshold;
    return (kSoftClipThreshold + kSoftClipShoulder * over / (kSoftClipShoulder + over)) / m;
}

float sanitize_smooth_seconds(float seconds) {
    if (std::isnan(seconds)) return kBackdropSmoothSeconds;
    return std::clamp(seconds, 0.0f, 5.0f);
}

float smooth_seconds_from_config(const std::string& text) {
    static const std::string key = "\"backdropSmoothing\":";
    const size_t at = text.find(key);
    if (at == std::string::npos) return kBackdropSmoothSeconds;
    const char* v = text.c_str() + at + key.size();
    if (std::strncmp(v, "false", 5) == 0) return 0;
    if (std::strncmp(v, "true", 4) == 0) return kBackdropSmoothSeconds;
    char* end = nullptr;
    const float s = std::strtof(v, &end);
    if (end == v) return kBackdropSmoothSeconds;
    return sanitize_smooth_seconds(s);
}

float Settle::next(double now, uint64_t run, float seconds) {
    const bool over = !kept_ || run != run_ || now < last_ || !(seconds > 0);
    kept_ = true;
    run_ = run;
    const double dt = now - last_;
    last_ = now;
    if (over) return 1.0f;
    return static_cast<float>(1.0 - std::exp(-dt / seconds));
}

bool Backdrop::ask(KilnOwner owner, const KilnScreenBackdrop& raw) {
    if (raw.size < sizeof(KilnScreenBackdrop) || (raw.mode != KILN_SCREEN_BACKDROP_BLUR && raw.mode != KILN_SCREEN_BACKDROP_DIM)) return false;
    const KilnScreenBackdrop b = sanitize(raw);
    std::lock_guard<std::mutex> lk(mu_);
    const uint64_t seq = ++seq_;
    for (Ask& a : asks_)
        if (a.owner == owner) {
            a.b = b;
            a.seq = seq;
            return true;
        }
    asks_.push_back({owner, b, seq});
    return true;
}

bool Backdrop::let_go(KilnOwner owner, bool immediate) {
    std::lock_guard<std::mutex> lk(mu_);
    const auto it = std::find_if(asks_.begin(), asks_.end(), [&](const Ask& a) { return a.owner == owner; });
    if (it == asks_.end()) return false;
    asks_.erase(it);
    if (asks_.empty() && immediate) {
        // gone from the next frame: nothing left to fade
        started_ = false;
        level_ = shown_ = 0;
    }
    return true;
}

void Backdrop::clear() {
    std::lock_guard<std::mutex> lk(mu_);
    asks_.clear();
    level_ = shown_ = 0;
    started_ = false;
}

uint32_t Backdrop::owners() const {
    std::lock_guard<std::mutex> lk(mu_);
    return static_cast<uint32_t>(asks_.size());
}

uint32_t Backdrop::asked_mode() const {
    std::lock_guard<std::mutex> lk(mu_);
    const Ask* latest = nullptr;
    for (const Ask& a : asks_)
        if (!latest || a.seq > latest->seq) latest = &a;
    return latest ? latest->b.mode : KILN_SCREEN_BACKDROP_NONE;
}

bool Backdrop::active() const {
    std::lock_guard<std::mutex> lk(mu_);
    return !asks_.empty() || (started_ && level_ > 0);
}

float Backdrop::level() const {
    std::lock_guard<std::mutex> lk(mu_);
    return shown_;
}

bool Backdrop::compose(double now, bool can_draw, BackdropFrame& f) {
    std::lock_guard<std::mutex> lk(mu_);
    f = BackdropFrame{};
    const Ask* latest = nullptr;
    for (const Ask& a : asks_)
        if (!latest || a.seq > latest->seq) latest = &a;
    if (latest) current_ = latest->b;
    if (!started_) {
        // nothing shown yet: its clock starts at the first frame the pass can draw it
        if (!latest || !can_draw) return false;
        started_ = true;
        last_ = now;
        level_ = 0;
        ++run_;  // a new showing: the blur's smoothing starts from its first frame
    }
    const double dt = std::max(0.0, now - last_);
    last_ = now;
    if (latest) {
        level_ = current_.fade_in > 0 ? std::min(1.0f, level_ + static_cast<float>(dt / current_.fade_in)) : 1.0f;
    } else {
        level_ = current_.fade_out > 0 ? std::max(0.0f, level_ - static_cast<float>(dt / current_.fade_out)) : 0.0f;
        if (level_ <= 0) {
            // ended: the next ask fades in from nothing again
            started_ = false;
            shown_ = 0;
            return false;
        }
    }
    shown_ = level_ * current_.strength;
    f.mode = current_.mode;
    f.weight = shown_;
    f.look = to_gpu(current_);
    f.now = now;
    f.run = run_;
    return f.weight > 0;
}

}  // namespace kscreen
