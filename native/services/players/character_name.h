// SPDX-License-Identifier: MIT
// gate: binder playerState (character display names through kiln.items' qualified custom-string read)
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string_view>
#include "services/kiln_items.h"

namespace kiln::players {
// The display-text contract used by EMF's player_strings/manifest (MIT): well-formed UTF-8, no controls,
// bidi controls, line/paragraph separators or interlinear annotation controls. Never an identity key.
inline bool character_display_text(std::string_view text) {
    if (text.empty()) return false;
    for (size_t i = 0; i < text.size();) {
        const auto lead = static_cast<uint8_t>(text[i]);
        const size_t n = lead < 0x80 ? 1 : lead >= 0xc2 && lead <= 0xdf ? 2 :
                         lead >= 0xe0 && lead <= 0xef ? 3 : lead >= 0xf0 && lead <= 0xf4 ? 4 : 0;
        if (!n || n > text.size() - i) return false;
        uint32_t cp = lead & (n == 1 ? 0x7f : n == 2 ? 0x1f : n == 3 ? 0x0f : 0x07);
        for (size_t j = 1; j < n; ++j) {
            const auto b = static_cast<uint8_t>(text[i + j]);
            if ((b & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (b & 0x3f);
        }
        const uint32_t minimum[] = {0, 0, 0x80, 0x800, 0x10000};
        if (cp < minimum[n] || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff)) return false;
        if (cp < 0x20 || (cp >= 0x7f && cp <= 0x9f) || cp == 0x061c || cp == 0x200e || cp == 0x200f ||
            (cp >= 0x2028 && cp <= 0x202e) || (cp >= 0x2066 && cp <= 0x2069) || (cp >= 0xfff9 && cp <= 0xfffb)) return false;
        i += n;
    }
    return true;
}

inline KilnResult read_character_name(const KilnApi* api, const KilnItemsApi* items, KilnEntity entity,
                                      char* buf, uint32_t capacity, uint32_t* length) {
    if (length) *length = 0;
    if (buf && capacity) buf[0] = 0;
    if (!entity || (capacity && !buf)) return KILN_ERR_INVALID_ARGUMENT;
    if (!api || !api->on_tick_thread || !api->world) return KILN_ERR_UNAVAILABLE;
    if (!api->on_tick_thread()) return KILN_ERR_WRONG_THREAD;
    if (!api->world(KILN_WORLD_SERVER)) return KILN_ERR_UNAVAILABLE;
    if (!items || items->header.size < offsetof(KilnItemsApi, container_name) + sizeof(items->container_name) ||
        !items->container_name) return KILN_ERR_UNAVAILABLE;
    // The game's custom string record holds at most 256 bytes. Read it whole so validation never sees a cut character.
    char text[257]{};
    uint32_t size = 0;
    const auto rc = items->container_name(entity, text, sizeof text, &size);
    if (rc != KILN_OK) return rc == KILN_ERR_BUFFER_TOO_SMALL ? KILN_ERR_UNAVAILABLE : rc;
    if (size > 256 || !character_display_text(std::string_view(text, size))) return KILN_ERR_NOT_FOUND;
    if (length) *length = size;
    size_t n = capacity ? std::min<size_t>(size, capacity - 1) : 0;
    while (n && n < size && (static_cast<uint8_t>(text[n]) & 0xc0) == 0x80) --n;
    if (buf && capacity) { std::memcpy(buf, text, n); buf[n] = 0; }
    return n == size ? KILN_OK : KILN_ERR_BUFFER_TOO_SMALL;
}
}
