// SPDX-License-Identifier: MIT
// kiln.worldtables' large shape previews (K11, since 0.2.0-dev.32.16): room in the client's shape preview for a scaled shape's ghost.
// The client draws a ghost from a preview object a pool hands out per fill: a small array of cells with inline room for the game's own
// shapes, an allocator slot, and a bitset of the same room. A fill past that room gives up, and the ghost is not drawn. Two mid hooks
// (preview.cpp) give a fresh object, and the rotation's stack copy of it, Kiln's allocator in the game's allocator interface, so the
// game's own code frees what Kiln gave. Every offset is the build's own (sigdb captures, sigdb/symbols/client.d/shape-preview.json);
// this part is portable, so the host test checks what Kiln makes of them.
#pragma once
#include <cstdint>
#include <string>

#include "merge.h"
#ifdef _WIN32
#include "kiln_api.h"
#endif

namespace kwt::preview {

// The captures: offsets into a preview object (data .. bits_inline_cap), the offset of the rotation's allocator slot from its rsp,
// the allocator interface's slots, and the tag bit that lets an array allocate.
struct Layout {
    int64_t data = 0, count = 0, capacity = 0, allocator = 0, inline_data = 0, inline_cap = 0, inline_bytes = 0;
    int64_t bits = 0, bits_capacity = 0, bits_allocator = 0, bits_inline = 0, bits_inline_cap = 0;
    int64_t rotate_allocator = 0, alloc_slot = 0, free_slot = 0, tag = 0;
    // one cell's bytes in the array (the inline bytes over the inline room); 0 when they don't divide
    int64_t cell_bytes() const { return inline_cap > 0 && inline_bytes > 0 && inline_bytes % inline_cap == 0 ? inline_bytes / inline_cap : 0; }
};

// "" when the captures describe one object Kiln can give room to, else why not. It checks the captures against each other (a small
// array's pointer, count, capacity, grow and allocator words in a row; the inline rooms past the fields), never against numbers of
// its own.
inline std::string check(const Layout& l) {
    const int64_t words[] = {l.data, l.count, l.capacity, l.allocator, l.bits, l.bits_capacity, l.bits_allocator, l.rotate_allocator};
    for (int64_t w : words)
        if (w <= 0 || w >= 0x10000 || w % 8) return "a preview field's offset is not a word of the object";
    // the array is {data, count, capacity, grow, allocator}: what the destructor and resize address through `data`
    if (l.count != l.data + 8 || l.capacity != l.data + 16 || l.allocator != l.data + 32) return "the preview's cell array is not one small array";
    if (l.cell_bytes() != 1 && l.cell_bytes() != 2 && l.cell_bytes() != 4 && l.cell_bytes() != 8) return "the preview's inline room is not whole cells";
    if (l.inline_data < l.allocator + 8 || l.inline_data + l.inline_bytes > l.bits) return "the preview's inline cells overlap its fields";
    if (l.bits_capacity != l.bits + 8 || l.bits_allocator != l.bits + 16 || l.bits_inline < l.bits_allocator + 8) return "the preview's bitset is not one bitset";
    if (l.bits_inline_cap <= 0 || l.bits_inline_cap % 64) return "the preview's bitset room is not whole words";
    if (l.inline_cap >= static_cast<int64_t>(kMaxPreviewCells)) return "the game's preview already holds " + std::to_string(l.inline_cap) + " cells";
    if (l.alloc_slot <= 0 || l.free_slot <= 0 || l.alloc_slot % 8 || l.free_slot % 8 || l.alloc_slot >= 0x100 || l.free_slot >= 0x100 || l.alloc_slot == l.free_slot)
        return "the allocator's functions are not two slots of its table";
    if (l.tag <= 0 || l.tag >= 8 || (l.tag & (l.tag - 1))) return "the allocator tag is not a low bit of a pointer";
    return "";
}

// The room Kiln gives an object whose fill wants `cells`: none (cells 0) when the game's own room holds it or it is past
// kMaxPreviewCells; else kMaxPreviewCells cells, their bytes, and a bitset of as many bits in whole 64-bit words.
struct Room {
    uint64_t cells = 0, data_bytes = 0, bits_bytes = 0;
};
inline Room room_for(const Layout& l, uint64_t cells) {
    if (l.cell_bytes() == 0 || cells <= static_cast<uint64_t>(l.inline_cap) || cells > kMaxPreviewCells) return {};
    return {kMaxPreviewCells, uint64_t{kMaxPreviewCells} * static_cast<uint64_t>(l.cell_bytes()), (uint64_t{kMaxPreviewCells} + 63) / 64 * 8};
}

#ifdef _WIN32
// What the client can do (preview.cpp): `ready` when the build's layout checks and both sites are the game's own code, with the
// game's own room (game_cells); else the capability row's reason (KILN_CAP_REASON_*) and text. Installs nothing.
struct Probe {
    bool ready = false;
    uint32_t reason = 0;
    std::string text;
    uint64_t game_cells = 0;
};
Probe probe(const KilnApi* api);
// Installs the two hooks once, after a ready probe. false + *why: nothing of them is left in.
bool arm(const KilnApi* api, KilnOwner owner, std::string* why);
bool armed();
// Preview objects given Kiln's room so far.
uint64_t grown();
#endif

}  // namespace kwt::preview
