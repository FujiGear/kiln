// SPDX-License-Identifier: MIT
// Pure personal-pin list validation/copy and sampled identity diff. No game pointers are dereferenced here.
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>
#include "services/kiln_pins.h"

namespace kmk::pins {
constexpr uint32_t kCapacity = 1024;  // the qualified engine pool, not a per-mod policy
struct Header { uintptr_t head = 0, tail = 0; uint64_t count = 0; };
struct Node {
    int64_t x = 0, y = 0, z = 0;
    uint8_t colour = 0, padding1[3]{};
    uint32_t type = 0;
    char name[128]{};
    uint8_t name_len = 0, padding2[7]{};
    uint32_t slot = 0, padding3 = 0;
    uintptr_t prev = 0, next = 0;
};
static_assert(sizeof(Header) == 24 && sizeof(Node) == 0xc0);
static_assert(offsetof(Node, colour) == 0x18 && offsetof(Node, type) == 0x1c && offsetof(Node, name) == 0x20);
static_assert(offsetof(Node, name_len) == 0xa0 && offsetof(Node, slot) == 0xa8);
static_assert(offsetof(Node, prev) == 0xb0 && offsetof(Node, next) == 0xb8);
struct Observed { uint32_t slot = 0; KilnPin pin{}; };  // private slot: never exposed in the public id
inline KilnPin absent() { KilnPin p{}; p.size = sizeof p; return p; }
inline bool same_payload(const KilnPin& a, const KilnPin& b) {
    return a.x == b.x && a.y == b.y && a.z == b.z && a.type == b.type && a.colour == b.colour &&
           a.name_len == b.name_len && std::memcmp(a.name, b.name, a.name_len) == 0;
}
template<class Read>
bool walk(const Header& header, Read read, std::vector<Observed>* out, const char** why) {
    out->clear();
    auto fail = [&](const char* text) { *why = text; return false; };
    if (header.count > kCapacity) return fail("personal-pin count exceeds the qualified 1024-slot engine pool");
    std::vector<Observed> rows;
    rows.reserve(static_cast<size_t>(header.count));
    std::array<uintptr_t, kCapacity> seen{};
    std::array<bool, kCapacity> slots{};
    uintptr_t at = header.head, prev = 0;
    for (size_t i = 0; i < static_cast<size_t>(header.count); ++i) {
        if (!at || std::find(seen.begin(), seen.begin() + i, at) != seen.begin() + i)
            return fail("personal-pin list ended early or contains a cycle");
        seen[i] = at;
        Node n{};
        if (!read(at, &n)) return fail("personal-pin node could not be read safely");
        if (n.prev != prev) return fail("personal-pin previous link is inconsistent");
        if (n.slot >= kCapacity || slots[n.slot]) return fail("personal-pin slot is out of bounds or duplicated");
        if (n.name_len > sizeof n.name || n.colour > KILN_PIN_BLACK) return fail("personal-pin payload has an invalid name length or colour");
        slots[n.slot] = true;
        KilnPin p = absent();
        p.x = n.x; p.y = n.y; p.z = n.z; p.type = n.type; p.colour = n.colour; p.name_len = n.name_len;
        std::memcpy(p.name, n.name, n.name_len);  // counted copy: no borrowed view and no NUL assumption
        rows.push_back({n.slot, p});
        prev = at; at = n.next;
    }
    if (at || prev != header.tail) return fail("personal-pin count, tail or next link is inconsistent");
    *why = "";
    *out = std::move(rows);
    return true;
}

class Diff {
public:
    const std::vector<Observed>& rows() const { return rows_; }
    uint32_t epoch() const { return active_ ? epoch_ : 0; }
    uint64_t sequence() const { return sequence_; }
    std::vector<KilnPinEvent> clear() {
        std::vector<KilnPinEvent> events;
        if (active_) emit(events, KILN_PIN_RESET, absent(), absent());
        active_ = false; rows_.clear(); session_ = 0; registry_ = 0;
        return events;
    }
    std::vector<KilnPinEvent> update(uint64_t session, uintptr_t registry, std::vector<Observed> rows) {
        std::vector<KilnPinEvent> events;
        if (!active_ || session_ != session || registry_ != registry) {
            if (epoch_ == std::numeric_limits<uint32_t>::max()) throw std::overflow_error("personal-pin epochs exhausted");
            ++epoch_; serial_ = 0; rows_.clear(); active_ = true; session_ = session; registry_ = registry;
            emit(events, KILN_PIN_RESET, absent(), absent());
        }
        std::array<int, kCapacity> old{}, fresh{}; old.fill(-1); fresh.fill(-1);
        for (size_t i = 0; i < rows_.size(); ++i) old[rows_[i].slot] = static_cast<int>(i);
        for (size_t i = 0; i < rows.size(); ++i) {
            if (rows[i].slot >= kCapacity || fresh[rows[i].slot] != -1) throw std::invalid_argument("invalid personal-pin slots");
            fresh[rows[i].slot] = static_cast<int>(i);
        }
        // Conservative identity: sampled edits cannot be distinguished from same-address pool-slot reuse.
        for (const auto& row : rows_) {
            const int next = fresh[row.slot];
            if (next < 0 || !same_payload(row.pin, rows[static_cast<size_t>(next)].pin))
                emit(events, KILN_PIN_REMOVED, row.pin, absent());
        }
        for (auto& row : rows) {
            const int before = old[row.slot];
            if (before >= 0 && same_payload(rows_[static_cast<size_t>(before)].pin, row.pin)) {
                row.pin.id = rows_[static_cast<size_t>(before)].pin.id;
            } else {
                if (serial_ == std::numeric_limits<uint32_t>::max()) throw std::overflow_error("personal-pin serials exhausted");
                row.pin.id = (static_cast<uint64_t>(epoch_) << 32) | ++serial_;
                emit(events, KILN_PIN_ADDED, absent(), row.pin);
            }
        }
        rows_ = std::move(rows);
        return events;
    }
private:
    void emit(std::vector<KilnPinEvent>& out, uint32_t kind, const KilnPin& before, const KilnPin& after) {
        if (sequence_ == std::numeric_limits<uint64_t>::max()) throw std::overflow_error("personal-pin sequences exhausted");
        out.push_back({sizeof(KilnPinEvent), kind, ++sequence_, before, after});
    }
    bool active_ = false;
    uint32_t epoch_ = 0, serial_ = 0;
    uint64_t session_ = 0, sequence_ = 0;
    uintptr_t registry_ = 0;
    std::vector<Observed> rows_;
};
}  // namespace kmk::pins
