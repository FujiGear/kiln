// SPDX-License-Identifier: MIT
// The item the game shows for a new item (shown_self.h, used by newcontent.cpp's client hooks content/ItemShown,
// content/ItemShownTooltip and content/ItemShownPresentation): where the game would show a new item as its root base
// item, it shows the new item itself; everything else stays the game's. On the host, with the client 27063612 helper's
// answers (docs/re/building.md "In an inventory").
#include "../shown_self.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <thread>
#include <vector>

static int fails = 0;
#define CHECK(c)                                                    \
    do {                                                            \
        if (!(c)) {                                                 \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++fails;                                                \
        }                                                           \
    } while (0)

namespace shown = kc::shown;

// The game's items of the swap (ids from the game data, test fixtures only: Kiln compiles none of them in).
constexpr uint32_t kHammer = 0x2950da8d;          // Tool_Quickbuilder_Hammer (shown as itself)
constexpr uint32_t kHammerImproved = 0x57855b62;  // Tool_Quickbuilder_Hammer_Improved (the game shows it as kHammer)
constexpr uint32_t kShape = 0x1d0c3a77;           // a building shape (IsBlueprint: the game shows it as kHammer)
constexpr uint32_t kCopy = 0xf2b25a77;            // belka_strelka's PropOrganizer_PropHammerCopy (BaseOn the hammer)
constexpr uint32_t kCopyOfCopy = 0x0a11c0de;      // BaseOn kCopy
constexpr uint32_t kShapeCopy = 0x5aa9e000;       // BaseOn kShape
constexpr uint32_t kImprovedCopy = 0x1aa9e001;    // BaseOn kHammerImproved

static shown::Identity answer(uint32_t item, uint8_t present = 1) { return shown::Identity{item, 0x1111, 0x2222, present, {}}; }

// An ItemInfo the tooltip / presentation sites hold: its first 4 bytes are the item id (the sites compare them so).
struct Info {
    uint32_t id;
    uint8_t rest[60];
};
static bool read32(uint64_t p, uint32_t* out) {
    if (!p) return false;
    std::memcpy(out, reinterpret_cast<const void*>(p), 4);
    return true;
}
static uint64_t at(const Info& i) { return reinterpret_cast<uint64_t>(&i); }

int main() {
    shown::Roots roots;
    CHECK(shown::identity_layout(4, 8, 12));
    CHECK(!shown::identity_layout(8, 8, 12));
    CHECK(!shown::identity_layout(4, 12, 12));
    CHECK(!shown::identity_layout(4, 8, 16));
    // No new items: the game's answers stand.
    {
        shown::Identity a = answer(kHammer);
        CHECK(!shown::fix_identity(roots, kCopy, &a));
        CHECK(a.present == 1 && a.item == kHammer);
        CHECK(roots.empty());
    }
    // A definition's root base: a game base is the root; a new base passes its own root on.
    CHECK(shown::root_base(kHammer, false, 0) == kHammer);
    CHECK(shown::root_base(kCopy, true, kHammer) == kHammer);
    CHECK(shown::root_base(kCopy, true, 0) == 0);  // the new base has no root yet: none (the game's answer stands)

    roots.set(kCopy, kHammer);
    roots.set(kCopyOfCopy, shown::root_base(kCopy, true, roots.root_of(kCopy)));
    roots.set(kShapeCopy, kShape);
    roots.set(kImprovedCopy, kHammerImproved);
    CHECK(!roots.empty());
    CHECK(roots.root_of(kCopy) == kHammer && roots.root_of(kCopyOfCopy) == kHammer && roots.root_of(kHammer) == 0);

    // The item view helper (its 16-byte answer): a copy of the Construction Hammer, which the game shows as the hammer,
    // is shown as itself (present 0: the callers name, describe and draw the item itself).
    {
        shown::Identity a = answer(kHammer);
        CHECK(shown::fix_identity(roots, kCopy, &a));
        CHECK(a.present == 0);
        shown::Identity b = answer(kHammer);
        CHECK(shown::fix_identity(roots, kCopyOfCopy, &b) && b.present == 0);  // a copy of the copy: its root is the hammer
    }
    // ... while a copy of a building shape stays the tool it is picked with, and a copy of the improved hammer stays what
    // the game shows its base as (the Construction Hammer), as do the game's own items.
    {
        shown::Identity a = answer(kHammer), b = answer(kHammer), c = answer(kHammer), d = answer(kHammer);
        CHECK(!shown::fix_identity(roots, kShapeCopy, &a) && a.present == 1 && a.item == kHammer);
        CHECK(!shown::fix_identity(roots, kImprovedCopy, &b) && b.present == 1);
        CHECK(!shown::fix_identity(roots, kHammer, &c) && c.present == 1);  // the hammer itself: shown as itself already
        CHECK(!shown::fix_identity(roots, kShape, &d) && d.present == 1);   // the game's shape: the hammer
        shown::Identity none = answer(0, 0);
        CHECK(!shown::fix_identity(roots, kCopy, &none) && none.present == 0);  // no swap: nothing to undo
        CHECK(!shown::fix_identity(roots, kCopy, nullptr));
    }
    CHECK(!shown::self(roots, 0, kHammer) && !shown::self(roots, kCopy, 0) && !shown::self(roots, kCopy, kCopy));

    // The tooltip and the presentation constructor: the ItemInfo looked up for the tool becomes the item's own, so the
    // site's own "shown id == item id" test keeps the item's name.
    {
        Info hammer{kHammer, {}}, copy{kCopy, {}}, shape_copy{kShapeCopy, {}}, shape{kShape, {}};
        CHECK(shown::fix_shown(roots, at(hammer), at(copy), read32) == at(copy));
        CHECK(shown::fix_shown(roots, at(hammer), at(shape_copy), read32) == at(hammer));
        CHECK(shown::fix_shown(roots, at(hammer), at(shape), read32) == at(hammer));
        CHECK(shown::fix_shown(roots, at(hammer), at(hammer), read32) == at(hammer));
        CHECK(shown::fix_shown(roots, 0, at(copy), read32) == 0);  // the tool is not in the registry: the game's null stays
        CHECK(shown::fix_shown(roots, at(hammer), 0, read32) == at(hammer));
        auto unreadable = [](uint64_t, uint32_t*) { return false; };
        CHECK(shown::fix_shown(roots, at(hammer), at(copy), unreadable) == at(hammer));  // a read fails: the game's answer
    }

    // A definition taken out (Forget, a pack rolled back): back to the game's answer.
    roots.erase(kCopy);
    {
        shown::Identity a = answer(kHammer);
        CHECK(!shown::fix_identity(roots, kCopy, &a) && a.present == 1);
    }
    roots.set(kCopy, 0);  // no root known: nothing kept
    CHECK(roots.root_of(kCopy) == 0);

    // The hooks read on the game's UI thread while definitions change on world threads: a reader always sees a whole map.
    {
        std::vector<std::thread> writers;
        std::atomic<bool> stop{false};
        std::atomic<uint64_t> seen{0};
        std::thread reader([&] {
            while (!stop.load(std::memory_order_relaxed)) {
                shown::Identity a = answer(kHammer);
                shown::fix_identity(roots, kCopyOfCopy, &a);
                if (a.present == 0) seen.fetch_add(1, std::memory_order_relaxed);
            }
        });
        for (int w = 0; w < 4; ++w)
            writers.emplace_back([&, w] {
                for (uint32_t i = 0; i < 2000; ++i) roots.set(0x10000000u + uint32_t(w) * 100000u + i, kShape);
            });
        for (auto& t : writers) t.join();
        stop.store(true);
        reader.join();
        CHECK(seen.load() > 0);
        CHECK(roots.root_of(0x10000000u + 3u * 100000u + 1999u) == kShape);
        CHECK(roots.root_of(kCopyOfCopy) == kHammer);
    }

    std::printf("shown-self-test: %s\n", fails ? "FAILED" : "all checks passed");
    return fails ? 1 : 0;
}
