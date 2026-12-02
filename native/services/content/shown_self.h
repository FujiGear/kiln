// SPDX-License-Identifier: MIT
// The item the game shows for a new item (since 0.2.0-dev.32.9; Discord #bug-reports, belka_strelka's "Prop Hammer").
// The game client names and draws an item whose ItemInfo.flags hold a building-tool flag as the tool that flag stands for
// (docs/re/building.md "In an inventory"): IsBlueprint is the Construction Hammer (Tool_Quickbuilder_Hammer), and so on for
// the Overgrowth, Decay and Sparkworks tools and the Summoning Staff. Three places do it, each from the tool's id written into
// the code: the item view helper (content/ItemShown, a 16-byte answer {item, name tag, description tag, present}), the
// tooltip (content/ItemShownTooltip) and the item presentation constructor (content/ItemShownPresentation). A kiln.content
// copy of such a tool keeps the flag, so the game named it after its base: the action bar, the bag and the workbench said
// "Construction Hammer" for a copy whose own name ("Prop Hammer") Kiln's texts and the copy's ItemInfo had right.
//
// The rule: where the game would show a new item as its root base (the game item at the end of its BaseOn chain), it shows the
// new item itself. So a copy of the Construction Hammer is a tool of its own, a copy of that copy too; a copy of a building
// shape still shows as the tool that picks it, and a copy of the improved hammer as what the game shows the improved hammer as
// (the Construction Hammer). The game's own items are never changed. Kiln.Items' ShownItems (Items.ShownAs) follows the same rule.
// Header only: tests/shown_self_test.cpp checks what newcontent.cpp's hooks run.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <cstddef>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <vector>

namespace kc::shown {

// New item id -> its root base (a game item's id). Written on world threads when a clone is built, read on the game's UI
// thread by the hooks without a lock: per shard an immutable map behind an atomic pointer, replaced on change; replaced maps
// stay alive as long as the table (a reader may still hold one), as kiln.content's texts do.
class Roots {
public:
    static constexpr size_t kShards = 64;
    using Map = std::unordered_map<uint32_t, uint32_t>;

    // Records (root != 0) or forgets (root == 0) a new item's root base.
    void set(uint32_t item, uint32_t root) {
        if (!item) return;
        std::lock_guard lock(mu_);
        std::atomic<const Map*>& slot = shards_[item & (kShards - 1)];
        const Map* old = slot.load(std::memory_order_acquire);
        const uint32_t have = find(old, item);
        if (have == root) return;
        auto next = std::make_unique<Map>(old ? *old : Map{});
        if (root) (*next)[item] = root;
        else next->erase(item);
        slot.store(next.get(), std::memory_order_release);
        maps_.push_back(std::move(next));
        if (!have) count_.fetch_add(1, std::memory_order_release);
        else if (!root) count_.fetch_sub(1, std::memory_order_release);
    }
    void erase(uint32_t item) { set(item, 0); }

    // The root base of a new item; 0 when it is none Kiln built (a game item, an unknown id).
    uint32_t root_of(uint32_t item) const {
        if (!item) return 0;
        return find(shards_[item & (kShards - 1)].load(std::memory_order_acquire), item);
    }
    bool empty() const { return count_.load(std::memory_order_acquire) == 0; }

private:
    static uint32_t find(const Map* m, uint32_t item) {
        if (!m) return 0;
        const auto it = m->find(item);
        return it == m->end() ? 0 : it->second;
    }
    std::array<std::atomic<const Map*>, kShards> shards_{};
    std::atomic<uint32_t> count_{0};
    std::mutex mu_;
    std::vector<std::unique_ptr<const Map>> maps_;  // every map ever published (under mu_)
};

// A definition's root base: the base id for a game item; else the accepted new base's root (0 when none is known). Merely
// having a definition under that id proves nothing: a refused collision may still name a game item.
inline uint32_t root_base(uint32_t base_id, bool base_is_new, uint32_t base_root) { return base_is_new ? base_root : base_id; }

// True when the game's swap shows `item` (a new item) as `shown`, its root base: then the item is shown as itself.
inline bool self(const Roots& roots, uint32_t item, uint32_t shown) {
    if (!item || !shown || item == shown) return false;
    const uint32_t root = roots.root_of(item);
    return root && root == shown;
}

// The item view helper's answer: the item shown, its name and description tags, present (0: no swap; its callers then name,
// describe and draw the item itself, as for any item without a tool flag).
struct Identity {
    uint32_t item, name, description;
    uint8_t present, reserved[3];
};
// The representation is Kiln's; the helper's actual stores are captured per build and checked before its hook is armed.
inline bool identity_layout(int64_t name, int64_t description, int64_t present) {
    return name == offsetof(Identity, name) && description == offsetof(Identity, description) && present == offsetof(Identity, present);
}

// After the game's helper answered for `item`: a swap to the item's root base becomes no swap. True when it changed the answer.
inline bool fix_identity(const Roots& roots, uint32_t item, Identity* out) {
    if (!out || !out->present || !self(roots, item, out->item)) return false;
    out->present = 0;
    return true;
}

// The tooltip and the presentation constructor, where they go on with the ItemInfo they looked the tool up as: `shown` (that
// ItemInfo, 0 when the tool is not in the registry) and `item` (the ItemInfo they show). Both start with the item id (the sites
// compare the two there). Returns the ItemInfo the site goes on with: the item's own when the game would show it as its root
// base, so the site's own "shown id == item id" test keeps the item's name.
template <class Read32>
uint64_t fix_shown(const Roots& roots, uint64_t shown, uint64_t item, Read32 read) {
    if (!shown || !item || shown == item || roots.empty()) return shown;
    uint32_t s = 0, i = 0;
    if (!read(shown, &s) || !read(item, &i)) return shown;
    return self(roots, i, s) ? item : shown;
}

}  // namespace kc::shown
