// SPDX-License-Identifier: MIT
// Pure host fixtures of the AI target codec over the layouts of server 26430253 (= client 26430625; the literal offsets
// below are the binder's former compiled-in ones: byte-identical there) and server 27054986; no game memory or Gate calls.
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "../ai_target_codec.h"
#include "ai_target_builds.h"

namespace {
namespace at = kw::aitarget;
const at::Layout& L = aibuilds::kOld;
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
        check(at::selected(L, s.data(), 0x888) == id, "selected: first TargetInfo entity " + std::to_string(id));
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
        check(at::select(L, s.data(), 0x888, c.target), label + " accepted");
        check(s.bytes == expected.bytes, label + " changes only id, wrapping counter and flags");
        check(at::selected(L, s.data(), 0x888) == c.target, label + " readback");
    }
    Selected s;
    s.u32(0x64, 42);
    s.u16(0x80, 7);
    Selected expected = s;
    expected.u16(0x80, 9);
    expected.data()[0x82] = 0;
    check(at::select(L, s.data(), 0x888, 42) && at::select(L, s.data(), 0x888, 42), "select: repeated same id accepted");
    check(s.bytes == expected.bytes, "select: same id still increments once per call and clears flags");
}

void test_forget_slot() {
    for (int slot = 0; slot < 6; ++slot) {
        Aggro a;
        Aggro expected = a;
        std::fill_n(expected.data() + slot * 0x1b0, 0x1b0, uint8_t{0});
        expected.u64(0xa28 + slot * 0x28, 0);
        const auto label = "forget_slot: slot " + std::to_string(slot);
        check(at::forget_slot(L, a.data(), 0xb20, slot), label + " accepted");
        check(a.bytes == expected.bytes, label + " zeros only the slot and its nextCheckTime");
    }
    for (int slot : {std::numeric_limits<int>::min(), -1, 6, std::numeric_limits<int>::max()}) {
        Aggro a;
        const auto before = a.bytes;
        check(!at::forget_slot(L, a.data(), 0xb20, slot), "forget_slot: invalid slot refused " + std::to_string(slot));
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
        check(at::slot_of(L, a.data(), 0xb20, 0x80001000u + slot) == slot, "slot_of: finds slot " + std::to_string(slot));
    }
    check(at::slot_of(L, a.data(), 0xb20, 0x12345678) == -1, "slot_of: does not search targetId");
    check(at::slot_of(L, a.data(), 0xb20, 99) == -1, "slot_of: absent entity is -1");
    check(a.bytes == before, "slot_of: leaves every byte untouched");
    a.u32(5 * 0x1b0 + 0x34, 0x80001000);
    check(at::slot_of(L, a.data(), 0xb20, 0x80001000) == 0, "slot_of: duplicate entity returns first slot");
    a.u32(2 * 0x1b0 + 0x34, 0);
    check(at::slot_of(L, a.data(), 0xb20, 0) == 2, "slot_of: zero matches the first empty entity slot");
}

void test_preference() {
    Aggro a;
    Aggro expected = a;
    expected.u64(0xb10, 0x7fffffffffffffff);
    check(at::prefer_arm(L, a.data(), 0xb20), "prefer_arm: accepted");
    check(a.bytes == expected.bytes, "prefer_arm: changes only the timer to INT64_MAX (not allowTargetSwitches)");
    check(at::switch_timer(L, a.data(), 0xb20) == std::numeric_limits<int64_t>::max(), "prefer_arm: INT64_MAX readback");
    check(at::prefer_arm(L, a.data(), 0xb20) && a.bytes == expected.bytes, "prefer_arm: idempotent");
    expected.u64(0xb10, 0);
    check(at::prefer_disarm(L, a.data(), 0xb20), "prefer_disarm: accepted");
    check(a.bytes == expected.bytes, "prefer_disarm: changes only the timer to zero (not allowTargetSwitches)");
    check(at::switch_timer(L, a.data(), 0xb20) == 0, "prefer_disarm: zero readback");
    check(at::prefer_disarm(L, a.data(), 0xb20) && a.bytes == expected.bytes, "prefer_disarm: idempotent");
    struct Case { uint64_t bytes; int64_t value; };
    const Case cases[] = {{0x123456789abcdef, 0x123456789abcdef}, {0xffffffffffffffff, -1},
                          {0x8000000000000000, std::numeric_limits<int64_t>::min()}};
    for (const auto& c : cases) {
        a.u64(0xb10, c.bytes);
        const auto before = a.bytes;
        check(at::switch_timer(L, a.data(), 0xb20) == c.value, "switch_timer: signed int64 " + std::to_string(c.value));
        check(a.bytes == before, "switch_timer: leaves every byte untouched");
    }
}

void test_invalid_sizes() {
    const size_t selected_sizes[] = {0, 0x64, 0x68, 0x83, 0x880, 0x887, 0x889, std::numeric_limits<size_t>::max()};
    for (size_t n : selected_sizes) {
        Selected s;
        const auto before = s.bytes;
        const auto label = "SelectedTargets size " + std::to_string(n);
        check(at::selected(L, s.data(), n) == 0, label + ": read refuses with zero");
        check(s.bytes == before, label + ": read leaves every byte untouched");
        check(!at::select(L, s.data(), n, 0x98765432), label + ": select refuses");
        check(s.bytes == before, label + ": select leaves every byte untouched");
        // A null pointer with every invalid size must also be refused without access.
        check(at::selected(L, nullptr, n) == 0 && !at::select(L, nullptr, n, 1), label + ": null refused");
    }
    const size_t aggro_sizes[] = {0, 0x34, 0x38, 0x1b0, 0xa20, 0xb10, 0xb18, 0xb19, 0xb1f, 0xb21,
                                  std::numeric_limits<size_t>::max()};
    for (size_t n : aggro_sizes) {
        Aggro a;
        a.u32(0x34, 42);
        const auto before = a.bytes;
        const auto label = "DynamicAggro size " + std::to_string(n);
        check(at::slot_of(L, a.data(), n, 42) == -1, label + ": slot_of refuses");
        check(at::switch_timer(L, a.data(), n) == 0, label + ": switch_timer refuses");
        check(a.bytes == before, label + ": reads leave every byte untouched");
        check(!at::forget_slot(L, a.data(), n, 0), label + ": forget_slot refuses");
        check(a.bytes == before, label + ": forget_slot leaves every byte untouched");
        check(!at::prefer_arm(L, a.data(), n), label + ": prefer_arm refuses");
        check(a.bytes == before, label + ": prefer_arm leaves every byte untouched");
        check(!at::prefer_disarm(L, a.data(), n), label + ": prefer_disarm refuses");
        check(a.bytes == before, label + ": prefer_disarm leaves every byte untouched");
        check(at::slot_of(L, nullptr, n, 42) == -1 && at::switch_timer(L, nullptr, n) == 0 &&
                  !at::forget_slot(L, nullptr, n, 0) && !at::prefer_arm(L, nullptr, n) && !at::prefer_disarm(L, nullptr, n),
              label + ": null refused");
    }
}

// Server 27054986: AggroTarget 0x1a8, path queries +0x9f0, timer +0xae0 in a 0xaf0 DynamicAggro; the old sizes refuse.
using AggroNew = Bytes<0xaf0>;
void test_new_build() {
    const at::Layout& N = aibuilds::kNew;
    for (int slot = 0; slot < 6; ++slot) {
        AggroNew a;
        AggroNew expected = a;
        std::fill_n(expected.data() + slot * 0x1a8, 0x1a8, uint8_t{0});
        expected.u64(0x9f8 + slot * 0x28, 0);
        const auto label = "27054986 forget_slot: slot " + std::to_string(slot);
        check(at::forget_slot(N, a.data(), 0xaf0, slot), label + " accepted");
        check(a.bytes == expected.bytes, label + " zeros only the 0x1a8-byte slot and its nextCheckTime at +0x9f8");
    }
    AggroNew a;
    for (int slot = 0; slot < 6; ++slot) a.u32(slot * 0x1a8 + 0x34, 0x80001000u + slot);
    a.u32(0x60, 0x12345678);  // currentTargetId (+0x60 now) is not the slot's entity
    bool all = true;
    for (int slot = 0; slot < 6; ++slot) all = all && at::slot_of(N, a.data(), 0xaf0, 0x80001000u + slot) == slot;
    check(all && at::slot_of(N, a.data(), 0xaf0, 0x12345678) == -1, "27054986 slot_of: entityId at +0x34 of each 0x1a8 slot");
    AggroNew t;
    AggroNew expected = t;
    expected.u64(0xae0, 0x7fffffffffffffff);
    check(at::prefer_arm(N, t.data(), 0xaf0) && t.bytes == expected.bytes &&
              at::switch_timer(N, t.data(), 0xaf0) == std::numeric_limits<int64_t>::max(),
          "27054986 prefer_arm: only the timer at +0xae0 (not allowTargetSwitches at +0xae8)");
    expected.u64(0xae0, 0);
    check(at::prefer_disarm(N, t.data(), 0xaf0) && t.bytes == expected.bytes, "27054986 prefer_disarm: the timer at +0xae0 back to 0");
    // a component of the other build's size is refused untouched, both ways
    AggroNew n;
    Aggro o;
    const auto nb = n.bytes;
    const auto ob = o.bytes;
    check(!at::forget_slot(N, n.data(), 0xb20, 0) && !at::prefer_arm(N, n.data(), 0xb20) && at::slot_of(N, n.data(), 0xb20, 0) == -1 &&
              !at::forget_slot(L, o.data(), 0xaf0, 0) && !at::prefer_arm(L, o.data(), 0xaf0) && n.bytes == nb && o.bytes == ob,
          "a DynamicAggro of the other build's size is refused without a byte changed");
    Selected s;
    s.u32(0x64, 77);
    check(at::selected(N, s.data(), 0x888) == 77, "27054986 selected: SelectedTargets unchanged (+0x64)");
}

// An unknown or broken layout refuses every operation without touching a byte.
void test_invalid_layouts() {
    std::vector<std::pair<std::string, at::Layout>> bad;
    bad.push_back({"unknown (default)", at::Layout{}});
    at::Layout l = L;
    l.switch_timer = 0x10;  // inside the slots
    bad.push_back({"timer inside the slots", l});
    l = L, l.target_entity = 0x1ae;  // the entity id crosses the slot's end
    bad.push_back({"entity id past its slot", l});
    l = L, l.queries = 0xa10;  // path queries overlap the last slot
    bad.push_back({"path queries over the slots", l});
    l = L, l.info_counter = 0x63;  // the counter overlaps the entity id
    bad.push_back({"counter over the entity", l});
    l = L, l.target_count = 0;
    bad.push_back({"no slots", l});
    l = L, l.target_count = 7;  // 7 slots do not fit before the path queries
    bad.push_back({"seven slots", l});
    l = L, l.selected_size = 0x60;
    bad.push_back({"SelectedTargets too small", l});
    for (const auto& [label, layout] : bad) {
        check(!at::valid(layout) && at::invalid(layout) != nullptr, "invalid layout: " + label);
        Aggro a;
        Selected s;
        const auto ab = a.bytes;
        const auto sb = s.bytes;
        const size_t an = layout.aggro_size, sn = layout.selected_size;
        check(!at::forget_slot(layout, a.data(), an, 0) && !at::prefer_arm(layout, a.data(), an) &&
                  !at::prefer_disarm(layout, a.data(), an) && at::slot_of(layout, a.data(), an, 0) == -1 &&
                  at::switch_timer(layout, a.data(), an) == 0 && !at::select(layout, s.data(), sn, 5) &&
                  at::selected(layout, s.data(), sn) == 0 && a.bytes == ab && s.bytes == sb,
              "invalid layout refuses every operation untouched: " + label);
    }
    check(at::valid(aibuilds::kOld) && at::valid(aibuilds::kNew), "both builds' layouts are valid");
}

void test_null() {
    check(at::selected(L, nullptr, 0x888) == 0, "selected: null at correct size returns zero");
    check(!at::select(L, nullptr, 0x888, 42), "select: null at correct size refused");
    check(!at::forget_slot(L, nullptr, 0xb20, 0), "forget_slot: null at correct size refused");
    check(at::slot_of(L, nullptr, 0xb20, 42) == -1, "slot_of: null at correct size returns -1");
    check(!at::prefer_arm(L, nullptr, 0xb20), "prefer_arm: null at correct size refused");
    check(!at::prefer_disarm(L, nullptr, 0xb20), "prefer_disarm: null at correct size refused");
    check(at::switch_timer(L, nullptr, 0xb20) == 0, "switch_timer: null at correct size returns zero");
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
    test_new_build();
    test_invalid_layouts();
    std::printf("ai_target_codec_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
