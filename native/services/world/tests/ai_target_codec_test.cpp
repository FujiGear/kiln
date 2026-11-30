// SPDX-License-Identifier: MIT
// Pure host fixtures for the matching server/client target layouts; no game memory or Gate calls.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>

#include "../ai_target_codec.h"

namespace {
namespace at = kw::aitarget;
int passed = 0, failed = 0;

void check(bool ok, const std::string& what) {
    if (ok) ++passed;
    else {
        ++failed;
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    }
}

// A one-byte prefix makes the component unaligned; both guards are included in every byte comparison.
template <size_t N> struct Bytes {
    alignas(8) std::array<uint8_t, N + 17> bytes{};
    Bytes() {
        for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = static_cast<uint8_t>(1 + (i * 37) % 255);
    }
    uint8_t* data() { return bytes.data() + 1; }
    const uint8_t* data() const { return bytes.data() + 1; }
    void u16(size_t offset, uint16_t v) {
        for (size_t i = 0; i < 2; ++i) data()[offset + i] = static_cast<uint8_t>(v >> (8 * i));
    }
    void u32(size_t offset, uint32_t v) {
        for (size_t i = 0; i < 4; ++i) data()[offset + i] = static_cast<uint8_t>(v >> (8 * i));
    }
    void u64(size_t offset, uint64_t v) {
        for (size_t i = 0; i < 8; ++i) data()[offset + i] = static_cast<uint8_t>(v >> (8 * i));
    }
};
using Selected = Bytes<0x888>;
using Aggro = Bytes<0xb20>;

void test_selected() {
    for (uint32_t id : {uint32_t{0}, uint32_t{1}, uint32_t{0x87654321}, std::numeric_limits<uint32_t>::max()}) {
        Selected s;
        s.u32(0x60, 0x12345678);  // root id is not the selected id
        s.u32(0x64, id);
        s.u32(0x88 + 0x64, 0x34567890);  // nor is the second TargetInfo
        const auto before = s.bytes;
        check(at::selected(s.data(), 0x888) == id, "selected: first TargetInfo entity " + std::to_string(id));
        check(s.bytes == before, "selected: leaves every byte untouched");
    }
}

void test_select() {
    struct Case { uint32_t target; uint16_t counter; };
    const Case cases[] = {{0x87654321, 0x1234}, {0, 0x3456}, {1, 0xfffe}, {0xffffffff, 0xffff}};
    for (const auto& c : cases) {
        Selected s;
        s.u32(0x64, 0x12345678);
        s.u16(0x80, c.counter);
        s.data()[0x82] = 0xff;
        Selected expected = s;
        expected.u32(0x64, c.target);
        expected.u16(0x80, static_cast<uint16_t>(c.counter + 1));
        expected.data()[0x82] = 0;
        const auto label = "select: target " + std::to_string(c.target) + " counter " + std::to_string(c.counter);
        check(at::select(s.data(), 0x888, c.target), label + " accepted");
        check(s.bytes == expected.bytes, label + " changes only id, wrapping counter and flags");
        check(at::selected(s.data(), 0x888) == c.target, label + " readback");
    }
    Selected s;
    s.u32(0x64, 42);
    s.u16(0x80, 7);
    Selected expected = s;
    expected.u16(0x80, 9);
    expected.data()[0x82] = 0;
    check(at::select(s.data(), 0x888, 42) && at::select(s.data(), 0x888, 42), "select: repeated same id accepted");
    check(s.bytes == expected.bytes, "select: same id still increments once per call and clears flags");
}

void test_forget_slot() {
    for (int slot = 0; slot < 6; ++slot) {
        Aggro a;
        Aggro expected = a;
        std::fill_n(expected.data() + slot * 0x1b0, 0x1b0, uint8_t{0});
        expected.u64(0xa28 + slot * 0x28, 0);
        const auto label = "forget_slot: slot " + std::to_string(slot);
        check(at::forget_slot(a.data(), 0xb20, slot), label + " accepted");
        check(a.bytes == expected.bytes, label + " zeros only the slot and its nextCheckTime");
    }
    for (int slot : {std::numeric_limits<int>::min(), -1, 6, std::numeric_limits<int>::max()}) {
        Aggro a;
        const auto before = a.bytes;
        check(!at::forget_slot(a.data(), 0xb20, slot), "forget_slot: invalid slot refused " + std::to_string(slot));
        check(a.bytes == before, "forget_slot: invalid slot leaves every byte untouched");
    }
}

void test_slot_of() {
    Aggro a;
    for (int slot = 0; slot < 6; ++slot) {
        a.u32(slot * 0x1b0 + 0x34, 0x80001000u + slot);
        a.u32(slot * 0x1b0 + 0x64, 0x12345678);  // targetId is a different field
    }
    const auto before = a.bytes;
    for (int slot = 0; slot < 6; ++slot) {
        check(at::slot_of(a.data(), 0xb20, 0x80001000u + slot) == slot, "slot_of: finds slot " + std::to_string(slot));
    }
    check(at::slot_of(a.data(), 0xb20, 0x12345678) == -1, "slot_of: does not search targetId");
    check(at::slot_of(a.data(), 0xb20, 99) == -1, "slot_of: absent entity is -1");
    check(a.bytes == before, "slot_of: leaves every byte untouched");
    a.u32(5 * 0x1b0 + 0x34, 0x80001000);
    check(at::slot_of(a.data(), 0xb20, 0x80001000) == 0, "slot_of: duplicate entity returns first slot");
    a.u32(2 * 0x1b0 + 0x34, 0);
    check(at::slot_of(a.data(), 0xb20, 0) == 2, "slot_of: zero matches the first empty entity slot");
}

void test_preference() {
    Aggro a;
    Aggro expected = a;
    expected.u64(0xb10, 0x7fffffffffffffff);
    check(at::prefer_arm(a.data(), 0xb20), "prefer_arm: accepted");
    check(a.bytes == expected.bytes, "prefer_arm: changes only the timer to INT64_MAX (not allowTargetSwitches)");
    check(at::switch_timer(a.data(), 0xb20) == std::numeric_limits<int64_t>::max(), "prefer_arm: INT64_MAX readback");
    check(at::prefer_arm(a.data(), 0xb20) && a.bytes == expected.bytes, "prefer_arm: idempotent");
    expected.u64(0xb10, 0);
    check(at::prefer_disarm(a.data(), 0xb20), "prefer_disarm: accepted");
    check(a.bytes == expected.bytes, "prefer_disarm: changes only the timer to zero (not allowTargetSwitches)");
    check(at::switch_timer(a.data(), 0xb20) == 0, "prefer_disarm: zero readback");
    check(at::prefer_disarm(a.data(), 0xb20) && a.bytes == expected.bytes, "prefer_disarm: idempotent");
    struct Case { uint64_t bytes; int64_t value; };
    const Case cases[] = {{0x123456789abcdef, 0x123456789abcdef}, {0xffffffffffffffff, -1},
                          {0x8000000000000000, std::numeric_limits<int64_t>::min()}};
    for (const auto& c : cases) {
        a.u64(0xb10, c.bytes);
        const auto before = a.bytes;
        check(at::switch_timer(a.data(), 0xb20) == c.value, "switch_timer: signed int64 " + std::to_string(c.value));
        check(a.bytes == before, "switch_timer: leaves every byte untouched");
    }
}

void test_invalid_sizes() {
    const size_t selected_sizes[] = {0, 0x64, 0x68, 0x83, 0x880, 0x887, 0x889, std::numeric_limits<size_t>::max()};
    for (size_t n : selected_sizes) {
        Selected s;
        const auto before = s.bytes;
        const auto label = "SelectedTargets size " + std::to_string(n);
        check(at::selected(s.data(), n) == 0, label + ": read refuses with zero");
        check(s.bytes == before, label + ": read leaves every byte untouched");
        check(!at::select(s.data(), n, 0x98765432), label + ": select refuses");
        check(s.bytes == before, label + ": select leaves every byte untouched");
        // A null pointer with every invalid size must also be refused without access.
        check(at::selected(nullptr, n) == 0 && !at::select(nullptr, n, 1), label + ": null refused");
    }
    const size_t aggro_sizes[] = {0, 0x34, 0x38, 0x1b0, 0xa20, 0xb10, 0xb18, 0xb19, 0xb1f, 0xb21,
                                  std::numeric_limits<size_t>::max()};
    for (size_t n : aggro_sizes) {
        Aggro a;
        a.u32(0x34, 42);
        const auto before = a.bytes;
        const auto label = "DynamicAggro size " + std::to_string(n);
        check(at::slot_of(a.data(), n, 42) == -1, label + ": slot_of refuses");
        check(at::switch_timer(a.data(), n) == 0, label + ": switch_timer refuses");
        check(a.bytes == before, label + ": reads leave every byte untouched");
        check(!at::forget_slot(a.data(), n, 0), label + ": forget_slot refuses");
        check(a.bytes == before, label + ": forget_slot leaves every byte untouched");
        check(!at::prefer_arm(a.data(), n), label + ": prefer_arm refuses");
        check(a.bytes == before, label + ": prefer_arm leaves every byte untouched");
        check(!at::prefer_disarm(a.data(), n), label + ": prefer_disarm refuses");
        check(a.bytes == before, label + ": prefer_disarm leaves every byte untouched");
        check(at::slot_of(nullptr, n, 42) == -1 && at::switch_timer(nullptr, n) == 0 &&
                  !at::forget_slot(nullptr, n, 0) && !at::prefer_arm(nullptr, n) && !at::prefer_disarm(nullptr, n),
              label + ": null refused");
    }
}

void test_null() {
    check(at::selected(nullptr, 0x888) == 0, "selected: null at correct size returns zero");
    check(!at::select(nullptr, 0x888, 42), "select: null at correct size refused");
    check(!at::forget_slot(nullptr, 0xb20, 0), "forget_slot: null at correct size refused");
    check(at::slot_of(nullptr, 0xb20, 42) == -1, "slot_of: null at correct size returns -1");
    check(!at::prefer_arm(nullptr, 0xb20), "prefer_arm: null at correct size refused");
    check(!at::prefer_disarm(nullptr, 0xb20), "prefer_disarm: null at correct size refused");
    check(at::switch_timer(nullptr, 0xb20) == 0, "switch_timer: null at correct size returns zero");
}
}  // namespace

int main() {
    test_selected();
    test_select();
    test_forget_slot();
    test_slot_of();
    test_preference();
    test_invalid_sizes();
    test_null();
    std::printf("ai_target_codec_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
