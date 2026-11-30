// SPDX-License-Identifier: MIT
// Shared JSONC manifest reader for native registry and boot folder discovery. Header-only C++17.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "kiln_blocks_json.hpp"

namespace kiln::manifest_json {

// File.ReadAllText and kiln-manage recognize BOMs before parsing manifests. Decode the shared
// UTF-16 and UTF-32 forms here so native folder discovery sees the same JSONC and generation.
inline std::string decode_wide(std::string_view text, size_t width, bool little) {
    const auto unit = [&](size_t offset) {
        uint32_t value = 0;
        for (size_t i = 0; i < width; ++i) {
            const auto byte = static_cast<unsigned char>(text[offset + i]);
            value |= static_cast<uint32_t>(byte) << (8 * (little ? i : width - 1 - i));
        }
        return value;
    };
    const auto low_surrogate = [](uint32_t cp) { return cp >= 0xdc00 && cp <= 0xdfff; };
    std::string out;
    out.reserve(text.size() / width);
    for (size_t at = 0; at < text.size();) {
        uint32_t cp = 0xfffd;
        if (text.size() - at >= width) cp = unit(at);
        at += width;
        if (width == 2 && cp >= 0xd800 && cp <= 0xdbff && at + width <= text.size()) {
            const uint32_t low = unit(at);
            if (low_surrogate(low)) {
                cp = 0x10000 + ((cp - 0xd800) << 10) + (low - 0xdc00);
                at += width;
            }
        }
        if ((cp >= 0xd800 && cp <= 0xdfff) || cp > 0x10ffff) cp = 0xfffd;
        const auto add = [&](uint32_t byte) { out.push_back(static_cast<char>(byte)); };
        if (cp < 0x80) {
            add(cp);
            continue;
        }
        if (cp < 0x800) {
            add(0xc0 | (cp >> 6));
        } else {
            if (cp < 0x10000) {
                add(0xe0 | (cp >> 12));
            } else {
                add(0xf0 | (cp >> 18));
                add(0x80 | ((cp >> 12) & 0x3f));
            }
            add(0x80 | ((cp >> 6) & 0x3f));
        }
        add(0x80 | (cp & 0x3f));
    }
    return out;
}

// The file's text as UTF-8: a BOM's UTF-32 LE, UTF-16 LE or BE decoded, anything else as it is (UTF-8, its BOM left
// for the JSON parser). For readers with a JSONC parser of their own (kiln.boot's manifest scan).
inline std::string utf8_text(const std::string& text) {
    const std::string_view bytes(text);
    if (bytes.substr(0, 4) == std::string_view("\xff\xfe\0\0", 4)) return decode_wide(bytes.substr(4), 4, true);
    if (bytes.substr(0, 2) == "\xff\xfe") return decode_wide(bytes.substr(2), 2, true);
    if (bytes.substr(0, 2) == "\xfe\xff") return decode_wide(bytes.substr(2), 2, false);
    return text;
}

// Comments, trailing commas, and at most 64 containers, as Kiln.Host and kiln-manage read.
template <class Json = nlohmann::json>
inline Json parse(const std::string& text) {
    return ::kiln::blocks_json::parse_relaxed<Json>(utf8_text(text));
}

}  // namespace kiln::manifest_json
