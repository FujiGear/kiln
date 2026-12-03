// SPDX-License-Identifier: MIT
// kiln.skills.canvas (kiln_skills_canvas.h, since 0.2.0-dev.32.13), the pure part: the UI state store's walk, the two
// blocks of the skill-tree page, the copy of its view and nodes, and the glide's writes. Plain C++ over a reader and a
// writer, so tests/test_canvas.cpp runs it on the host against a fake store. canvas.cpp is the game side.
//
// Credit: how the game keeps the page comes from GreeneyeDS' Find mod (find-enshrouded, src/skills.cpp, MIT): the UI
// system of any widget node holds a hash map of state blocks (buckets and a power-of-two mask; an entry {.., hash, next,
// .., record}; a record header with the block's hash and size, the block after it); the tree block holds its node
// entries (count, entries of a fixed size, each with its node's record: id, type, name, uiPosition) and its canvas
// block; the canvas block holds the zoom, the centre drawn, the zoom pivot, the view's size and middle, the view's
// widget and the glide's start time and from point. Every offset here is a sigdb constant of feature skills.canvas
// (client.d/skills-canvas.json), measured per build; nothing is compiled in.
#pragma once
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

#include "services/kiln_skills_canvas.h"

namespace kiln::skills::canvas {

// Every number the page needs (sigdb constants of skills.canvas; load fills it, ok() checks it).
struct Layout {
    // the UI system and its state store
    int64_t node_system = -1;  // widget node -> its UI system (pointer)
    int64_t buckets = -1, mask = -1;
    int64_t entry_hash = -1, entry_next = -1, entry_record = -1;
    int64_t record_hash = -1, record_size = -1, record_data = -1;
    // the two blocks
    uint64_t tree_hash = 0, canvas_hash = 0;
    int64_t tree_size = -1, canvas_size = -1;
    int64_t tree_canvas = -1, tree_entries = -1, tree_entry_size = -1, tree_count = -1, entry_node = -1;
    int64_t node_id = -1, node_type = -1, node_pos = -1;
    int64_t glide_start = -1, zoom = -1, widget = -1, centre = -1, target = -1, pivot = -1, from = -1, view_size = -1,
            middle = -1, scaled = -1;
    int64_t node_rect = -1;  // a widget node's rectangle (ui/node.rect)
    int64_t app_time = -1, time_now = -1;  // UiApp's frame context -> the UI clock -> now (ns)

    // The offsets are small and inside their blocks, the sizes plausible. Kiln's own bounds, not game values.
    bool ok() const {
        auto in = [](int64_t v, int64_t lo, int64_t hi) { return v >= lo && v <= hi; };
        const int64_t kSmall = 1 << 16, kField = 1 << 12;  // kiln-game-value: not a game value: Kiln's sanity bounds
        bool fields = in(node_system, 0, kField) && in(buckets, 0, kField) && in(mask, 0, kField) && in(entry_hash, 0, kField) &&
                      in(entry_next, 0, kField) && in(entry_record, 0, kField) && in(record_hash, 0, kField) &&
                      in(record_size, 0, kField) && in(record_data, 0, kField) && in(node_rect, 0, kField) &&
                      in(app_time, 0, kField) && in(time_now, 0, kField);
        bool tree = in(tree_size, 16, kSmall * 4) && in(tree_canvas, 0, tree_size - 8) && in(tree_entries, 0, tree_size - 1) &&
                    in(tree_entry_size, 16, kField) && in(tree_count, 0, tree_size - 2) && in(entry_node, 0, tree_entry_size - 8) &&
                    in(node_id, 0, kField) && in(node_type, 0, kField) && in(node_pos, 0, kField);
        bool canvas = in(canvas_size, 16, kSmall) && in(glide_start, 0, canvas_size - 8) && in(zoom, 0, canvas_size - 4) &&
                      in(widget, 0, canvas_size - 8) && in(centre, 0, canvas_size - 8) && in(target, 0, canvas_size - 8) &&
                      in(pivot, 0, canvas_size - 8) && in(from, 0, canvas_size - 8) && in(view_size, 0, canvas_size - 8) &&
                      in(middle, 0, canvas_size - 8) && in(scaled, 0, canvas_size - 8);
        return fields && tree && canvas && tree_hash != 0 && canvas_hash != 0;
    }
};

// Game memory through the host: false = the read or write failed (faulted, null).
struct Mem {
    virtual bool read(void* dst, uintptr_t src, size_t n) = 0;
    virtual bool write(uintptr_t dst, const void* src, size_t n) = 0;
    template <class T>
    bool rd(uintptr_t at, T* out) {
        return at && read(out, at, sizeof(T));
    }
    template <class T>
    bool wr(uintptr_t at, const T& v) {
        return at && write(at, &v, sizeof(T));
    }
    virtual ~Mem() = default;
};

inline uintptr_t at(uintptr_t base, int64_t off) { return base + static_cast<uintptr_t>(off); }

// Kiln's bounds on the store's walk: a mask past this, or a chain longer than this, is not walked (not game values).
inline constexpr uint32_t kMaskMax = 1u << 22, kChainMax = 4096;

// The UI system looks like one: a power-of-two-minus-one mask in bounds and a bucket array.
inline bool looks_like_system(Mem& m, uintptr_t sys, const Layout& l) {
    uint32_t mask = 0;
    uintptr_t buckets = 0;
    return sys && m.rd(at(sys, l.mask), &mask) && mask && !(mask & (mask + 1)) && mask <= kMaskMax &&
           m.rd(at(sys, l.buckets), &buckets) && buckets;
}

// The block's data still carries this hash and size in its record header (it was not freed and reused).
inline bool still_block(Mem& m, uintptr_t data, uint64_t hash, int64_t size, const Layout& l) {
    if (!data || data < static_cast<uintptr_t>(l.record_data)) return false;
    const uintptr_t rec = data - static_cast<uintptr_t>(l.record_data);
    uint64_t h = 0;
    uint32_t s = 0;
    return m.rd(at(rec, l.record_hash), &h) && h == hash && m.rd(at(rec, l.record_size), &s) && s == static_cast<uint64_t>(size);
}

// The store's block with this hash and size, or 0 (the last match of the walk, as Find takes it). A failed read ends the
// walk with 0 and *fault set.
inline uintptr_t find_block(Mem& m, uintptr_t sys, uint64_t hash, int64_t size, const Layout& l, bool* fault) {
    *fault = false;
    uint32_t mask = 0;
    uintptr_t buckets = 0;
    if (!m.rd(at(sys, l.mask), &mask) || !m.rd(at(sys, l.buckets), &buckets)) return *fault = true, 0;
    if (!buckets || !mask || (mask & (mask + 1)) || mask > kMaskMax) return 0;
    std::vector<uintptr_t> heads(static_cast<size_t>(mask) + 1);
    if (!m.read(heads.data(), buckets, heads.size() * sizeof(uintptr_t))) return *fault = true, 0;
    uintptr_t best = 0;
    for (uintptr_t e0 : heads) {
        uint32_t guard = 0;
        for (uintptr_t e = e0; e && guard < kChainMax; ++guard) {
            uint64_t h = 0;
            uintptr_t next = 0;
            if (!m.rd(at(e, l.entry_hash), &h) || !m.rd(at(e, l.entry_next), &next)) return *fault = true, 0;
            if (h == hash) {
                uintptr_t rec = 0;
                if (!m.rd(at(e, l.entry_record), &rec)) return *fault = true, 0;
                if (rec && still_block(m, at(rec, l.record_data), hash, size, l)) best = at(rec, l.record_data);
            }
            e = next;
        }
    }
    return best;
}

// The tree block's canvas block, when it still is one; else 0.
inline uintptr_t canvas_of(Mem& m, uintptr_t tree, const Layout& l) {
    uintptr_t c = 0;
    if (!m.rd(at(tree, l.tree_canvas), &c) || !c) return 0;
    return still_block(m, c, l.canvas_hash, l.canvas_size, l) ? c : 0;
}

// What one read of the page copies: the view (state's numbers) and the nodes.
struct Copy {
    KilnSkillsCanvasState view{};
    std::vector<KilnSkillsCanvasNode> nodes;
};

inline bool finite2(const float* v) { return std::isfinite(v[0]) && std::isfinite(v[1]); }

// Copies the canvas numbers and the tree's nodes. False: a read failed or a number is out of Kiln's bounds (*why).
inline bool read_page(Mem& m, uintptr_t tree, uintptr_t canvas, const Layout& l, Copy* out, const char** why) {
    float zoom = 0, centre[2] = {}, scaled[2] = {}, pivot[2] = {}, middle[2] = {}, size[2] = {}, rect[2] = {};
    uintptr_t widget = 0;
    if (!m.rd(at(canvas, l.zoom), &zoom) || !m.read(centre, at(canvas, l.centre), 8) || !m.read(scaled, at(canvas, l.scaled), 8) ||
        !m.read(pivot, at(canvas, l.pivot), 8) || !m.read(middle, at(canvas, l.middle), 8) ||
        !m.read(size, at(canvas, l.view_size), 8) || !m.rd(at(canvas, l.widget), &widget))
        return *why = "the canvas block could not be read", false;
    // the view's widget rectangle: where the view starts on the game's canvas (no widget: at 0, 0)
    if (widget && !m.read(rect, at(widget, l.node_rect), 8)) return *why = "the view's widget could not be read", false;
    // Kiln's bounds (not game values): a zoom of a usable view, UI units of a screen
    if (!(zoom > 0.0f && zoom < 100.0f) || !finite2(centre) || !finite2(scaled) || !finite2(pivot) || !finite2(middle) ||
        !finite2(size) || !finite2(rect) || !(size[0] >= 0 && size[1] >= 0 && size[0] < 1e6f && size[1] < 1e6f))
        return *why = "the canvas numbers are out of range", false;
    uint16_t count = 0;
    if (!m.rd(at(tree, l.tree_count), &count)) return *why = "the tree block could not be read", false;
    const int64_t room = (l.tree_count - l.tree_entries) / l.tree_entry_size;  // entries the block holds before its count
    const uint32_t n = static_cast<uint32_t>(count) > KILN_SKILLS_CANVAS_MAX_NODES ? KILN_SKILLS_CANVAS_MAX_NODES : count;
    if (room < 0 || n > static_cast<uint64_t>(room)) return *why = "the tree block's node count is out of range", false;
    out->nodes.clear();
    out->nodes.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
        const uintptr_t e = at(tree, l.tree_entries + static_cast<int64_t>(i) * l.tree_entry_size);
        uintptr_t rec = 0;
        if (!m.rd(at(e, l.entry_node), &rec)) return *why = "a node entry could not be read", false;
        if (!rec) continue;
        KilnSkillsCanvasNode node{};
        float pos[2] = {};
        if (!m.rd(at(rec, l.node_id), &node.id) || !m.rd(at(rec, l.node_type), &node.type) || !m.read(pos, at(rec, l.node_pos), 8))
            return *why = "a node record could not be read", false;
        if (!finite2(pos)) continue;
        node.x = pos[0];
        node.y = pos[1];
        out->nodes.push_back(node);
    }
    KilnSkillsCanvasState& v = out->view;
    v.zoom = zoom;
    v.centre_x = centre[0], v.centre_y = centre[1];
    v.scaled_x = scaled[0], v.scaled_y = scaled[1];
    v.pivot_x = pivot[0], v.pivot_y = pivot[1];
    v.middle_x = middle[0], v.middle_y = middle[1];
    v.view_x = rect[0], v.view_y = rect[1];
    v.view_w = size[0], v.view_h = size[1];
    v.nodes = static_cast<uint32_t>(out->nodes.size());
    return true;
}

// The game's glide to (x, y), canvas units, as Find writes it: the from point = the centre drawn (read first), then the
// centre and the target = the point, then the glide's start = the UI clock's now. False: a read or a write failed.
inline bool write_glide(Mem& m, uintptr_t canvas, float x, float y, uint64_t now_ns, const Layout& l) {
    if (!std::isfinite(x) || !std::isfinite(y)) return false;
    float shown[2] = {};
    const float xy[2] = {x, y};
    return m.read(shown, at(canvas, l.centre), 8) && m.write(at(canvas, l.from), shown, 8) &&
           m.write(at(canvas, l.centre), xy, 8) && m.write(at(canvas, l.target), xy, 8) && m.wr(at(canvas, l.glide_start), now_ns);
}

// Where a node shows, UI units of the game's canvas: view origin + middle + pivot - zoom * centre + zoom * position.
inline void project(const KilnSkillsCanvasState& v, float x, float y, float* ux, float* uy) {
    *ux = v.view_x + v.middle_x + v.pivot_x - v.scaled_x + x * v.zoom;
    *uy = v.view_y + v.middle_y + v.pivot_y - v.scaled_y + y * v.zoom;
}

// The demand window: a read in the last KILN_SKILLS_CANVAS_DEMAND_MS keeps the link copying.
inline bool demanded(uint64_t last_read_ms, uint64_t now_ms) {
    return last_read_ms && now_ms >= last_read_ms && now_ms - last_read_ms <= KILN_SKILLS_CANVAS_DEMAND_MS;
}

}  // namespace kiln::skills::canvas
