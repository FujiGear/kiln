// SPDX-License-Identifier: MIT
// Byte-only codec for the matching server/client AI target layouts. No game calls, Gate calls or I/O.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace kw::aitarget {

inline constexpr size_t kDynamicAggroSize = 0xb20;
inline constexpr size_t kTargetsOffset = 0x000;
inline constexpr size_t kTargetCount = 6;
inline constexpr size_t kTargetStride = 0x1b0;
inline constexpr size_t kTargetEntityIdOffset = 0x34;
inline constexpr size_t kPathQueriesOffset = 0xa20;
inline constexpr size_t kPathQueryStride = 0x28;
inline constexpr size_t kPathNextCheckTimeOffset = 0x08;
inline constexpr size_t kSwitchTimerOffset = 0xb10;
inline constexpr size_t kAllowTargetSwitchesOffset = 0xb18;

inline constexpr size_t kSelectedTargetsSize = 0x888;
inline constexpr size_t kTargetInfoCount = 16;
inline constexpr size_t kTargetInfoStride = 0x88;
inline constexpr size_t kTargetInfoEntityIdOffset = 0x64;
inline constexpr size_t kTargetInfoChangeCounterOffset = 0x80;
inline constexpr size_t kTargetInfoFlagsOffset = 0x82;

static_assert(kTargetEntityIdOffset + sizeof(uint32_t) <= kTargetStride);
static_assert(kTargetsOffset + kTargetCount * kTargetStride <= kPathQueriesOffset);
static_assert(kPathNextCheckTimeOffset + sizeof(int64_t) <= kPathQueryStride);
static_assert(kPathQueriesOffset + kTargetCount * kPathQueryStride <= kSwitchTimerOffset);
static_assert(kSwitchTimerOffset + sizeof(int64_t) <= kAllowTargetSwitchesOffset);
static_assert(kAllowTargetSwitchesOffset + sizeof(uint8_t) <= kDynamicAggroSize);
static_assert(kTargetInfoEntityIdOffset + sizeof(uint32_t) <= kTargetInfoStride);
static_assert(kTargetInfoChangeCounterOffset + sizeof(uint16_t) <= kTargetInfoStride);
static_assert(kTargetInfoFlagsOffset + sizeof(uint8_t) <= kTargetInfoStride);
static_assert(kTargetInfoCount * kTargetInfoStride <= kSelectedTargetsSize);

// Require the complete, exact layout size, even when a field is near the start. Invalid reads return 0 / -1;
// invalid mutations return false without changing any byte. memcpy permits unaligned component buffers.
inline uint32_t selected(const uint8_t* sel, size_t n) {
    if (n != kSelectedTargetsSize || !sel) return 0;
    uint32_t target;
    std::memcpy(&target, sel + kTargetInfoEntityIdOffset, sizeof target);
    return target;
}

inline bool select(uint8_t* sel, size_t n, uint32_t target) {
    if (n != kSelectedTargetsSize || !sel) return false;
    uint16_t counter;
    std::memcpy(&counter, sel + kTargetInfoChangeCounterOffset, sizeof counter);
    counter = static_cast<uint16_t>(counter + 1);
    std::memcpy(sel + kTargetInfoEntityIdOffset, &target, sizeof target);
    std::memcpy(sel + kTargetInfoChangeCounterOffset, &counter, sizeof counter);
    sel[kTargetInfoFlagsOffset] = 0;
    return true;
}

inline bool forget_slot(uint8_t* aggro, size_t n, int slot) {
    if (n != kDynamicAggroSize || !aggro || slot < 0 || slot >= static_cast<int>(kTargetCount)) return false;
    const auto i = static_cast<size_t>(slot);
    std::memset(aggro + kTargetsOffset + i * kTargetStride, 0, kTargetStride);
    std::memset(aggro + kPathQueriesOffset + i * kPathQueryStride + kPathNextCheckTimeOffset, 0, sizeof(int64_t));
    return true;
}

inline int slot_of(const uint8_t* aggro, size_t n, uint32_t entity) {
    if (n != kDynamicAggroSize || !aggro) return -1;
    for (size_t i = 0; i < kTargetCount; ++i) {
        uint32_t id;
        std::memcpy(&id, aggro + kTargetsOffset + i * kTargetStride + kTargetEntityIdOffset, sizeof id);
        if (id == entity) return static_cast<int>(i);
    }
    return -1;
}

inline bool prefer_arm(uint8_t* aggro, size_t n) {
    if (n != kDynamicAggroSize || !aggro) return false;
    const int64_t timer = std::numeric_limits<int64_t>::max();
    std::memcpy(aggro + kSwitchTimerOffset, &timer, sizeof timer);
    return true;
}

inline bool prefer_disarm(uint8_t* aggro, size_t n) {
    if (n != kDynamicAggroSize || !aggro) return false;
    const int64_t timer = 0;
    std::memcpy(aggro + kSwitchTimerOffset, &timer, sizeof timer);
    return true;
}

inline int64_t switch_timer(const uint8_t* aggro, size_t n) {
    if (n != kDynamicAggroSize || !aggro) return 0;
    int64_t timer;
    std::memcpy(&timer, aggro + kSwitchTimerOffset, sizeof timer);
    return timer;
}

}  // namespace kw::aitarget
