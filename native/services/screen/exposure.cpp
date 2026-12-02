// SPDX-License-Identifier: MIT
#include "exposure.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace kscreen {

float half_to_float(uint16_t h) {
    const int sign = (h >> 15) & 1;
    const int e = (h >> 10) & 0x1f;
    const int m = h & 0x3ff;
    float v;
    if (e == 0) v = std::ldexp(static_cast<float>(m), -24);  // zero and subnormals
    else if (e == 31) v = m ? NAN : INFINITY;
    else v = std::ldexp(static_cast<float>(m + 1024), e - 25);
    return sign ? -v : v;
}

bool reduce_measure(const uint16_t* texels, uint32_t count, float* log2_mean) {
    double sum = 0, n = 0;
    for (uint32_t i = 0; i < count; ++i) {
        const float mean = half_to_float(texels[i * 4 + 0]);
        const float texels_in = half_to_float(texels[i * 4 + 1]);
        if (!std::isfinite(mean) || !std::isfinite(texels_in)) return false;
        if (texels_in <= 0) continue;
        sum += static_cast<double>(mean) * texels_in;
        n += texels_in;
    }
    if (!(n > 0)) return false;
    *log2_mean = static_cast<float>(sum / n);
    return std::isfinite(*log2_mean);
}

float gain_for(float adapted_log2, const ExposureTuning& t) {
    if (!std::isfinite(adapted_log2)) return 1.0f;
    const float stops = (std::log2(t.target) - adapted_log2) * t.strength;
    return std::clamp(std::exp2(stops), t.min_gain, t.max_gain);
}

bool exposure_from_config(const std::string& text) {
    static const std::string key = "\"backdropExposure\":";
    const size_t at = text.find(key);
    if (at == std::string::npos) return true;
    const char* v = text.c_str() + at + key.size();
    if (std::strncmp(v, "false", 5) == 0) return false;
    char* end = nullptr;
    const double n = std::strtod(v, &end);
    return end == v || n != 0;
}

void Exposure::measured(double when, float log2_mean) {
    if (!std::isfinite(log2_mean) || !std::isfinite(when)) return;
    const float v = std::clamp(log2_mean, kExposureLog2Min, kExposureLog2Max);
    std::lock_guard<std::mutex> lk(mu_);
    const double dt = when - last_;
    // a frame older than the last one measured, come in late (a swapchain hands its images out of order): dropped
    if (seeded_ && dt < 0 && dt >= -kExposureTuning.reseed_gap) return;
    ++count_;
    measured_ = v;
    if (!seeded_ || dt < 0 || dt > kExposureTuning.reseed_gap) {
        seeded_ = true;
        adapted_ = v;
        ++seeds_;
    } else {
        const double k = 1.0 - std::exp(-dt / kExposureTuning.tau);
        adapted_ = static_cast<float>(adapted_ + (v - adapted_) * k);
    }
    last_ = when;
}

void Exposure::reset() {
    std::lock_guard<std::mutex> lk(mu_);
    seeded_ = false;
    adapted_ = measured_ = 0;
    last_ = 0;
    count_ = 0;
}

float Exposure::gain() const {
    std::lock_guard<std::mutex> lk(mu_);
    return seeded_ ? gain_for(adapted_) : 1.0f;
}

bool Exposure::seeded() const {
    std::lock_guard<std::mutex> lk(mu_);
    return seeded_;
}

float Exposure::adapted() const {
    std::lock_guard<std::mutex> lk(mu_);
    return adapted_;
}

float Exposure::last_measured() const {
    std::lock_guard<std::mutex> lk(mu_);
    return measured_;
}

uint32_t Exposure::seeds() const {
    std::lock_guard<std::mutex> lk(mu_);
    return seeds_;
}

uint32_t Exposure::measurements() const {
    std::lock_guard<std::mutex> lk(mu_);
    return count_;
}

}  // namespace kscreen
