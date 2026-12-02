// SPDX-License-Identifier: MIT
// Reader-local display labels, supplied by Kiln.Ui on service ticks through chat_lines KEYLABELS. No game memory.
// Body: u16 count, then (u8 id byte count, UTF-8 id, u8 label byte count, UTF-8 label) per entry. A replacement is atomic:
// any malformed/oversized body leaves the old map intact. chat_rich.cpp publishes immutable snapshots under g_mu.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

#include "chat_rich_wire.h"

namespace kui::chat_rich {
inline constexpr size_t kMaxKeyLabels = 256, kMaxKeyIdBytes = 64, kMaxKeyLabelBytes = 32;
inline constexpr size_t kMaxKeyLabelsBytes = 2 + kMaxKeyLabels * (2 + kMaxKeyIdBytes + kMaxKeyLabelBytes);

class KeyLabels {
public:
    bool replace(const uint8_t* data, size_t len) {
        if (!data || len > kMaxKeyLabelsBytes) return false;
        Reader r(data, len);
        uint16_t count = 0;
        if (!r.u16(&count) || count > kMaxKeyLabels) return false;
        std::unordered_map<std::string, std::string> next;
        auto text = [&](size_t cap, std::string* out) {
            uint8_t n = 0;
            if (!r.u8(&n) || n == 0 || n > cap || n > r.left()) return false;
            out->assign(r.here(), r.here() + n);  // owned transport bytes, like chat_rich_wire.h's string reader
            r.skip(n);
            return strict_text(*out);
        };
        for (uint16_t i = 0; i < count; ++i) {
            std::string id, label;
            if (!text(kMaxKeyIdBytes, &id) || !text(kMaxKeyLabelBytes, &label) || !next.emplace(id, label).second)
                return false;
        }
        if (r.left() != 0) return false;
        labels_ = std::move(next);
        return true;
    }

    std::string label(std::string_view id) const {
        auto it = labels_.find(std::string(id));
        return it == labels_.end() ? key_fallback(id) : it->second;
    }

private:
    std::unordered_map<std::string, std::string> labels_;
};
}  // namespace kui::chat_rich
