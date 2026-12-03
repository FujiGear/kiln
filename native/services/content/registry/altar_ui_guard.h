// SPDX-License-Identifier: MIT
// gate: binder definitions (the limits registry's client base-menu backstop)
#pragma once

#include <cstdint>
#include "kiln_api.h"

namespace kc::registry::altar_ui {

// On service ready, before a saved or joined world can load. Publishes the installation result.
void arm(const KilnApi* api, KilnOwner owner);

// The fill's operands describe the two neighboring UI array fields and the
// fixed vector inside each base info. Check their relationships before using them.
struct Layout {
    int64_t array, count, stride, list;

    bool valid(int64_t used, int64_t capacity, int64_t grow) const {
        return array > 0 && array <= 0x1000000 - 40 && array % 8 == 0 && count == array + 8 &&
               list >= 0 && list <= 0x7f - 24 && list % 8 == 0 &&
               used == list + 8 && capacity == list + 16 && grow == list + 24 &&
               stride >= list + 40 && stride <= 0x10000 && stride % 8 == 0;
    }
};

// Called within the native handler's exception guard. Only a base index
// already accepted by the game can be redirected to its rejection branch.
inline uintptr_t checked_base(const Layout& layout, uintptr_t ui, uintptr_t base) {
    if (!ui) return base;
    const auto count = *reinterpret_cast<const uint64_t*>(ui + layout.count);
    if (base >= count) return base;
    const auto bases = *reinterpret_cast<const uintptr_t*>(ui + layout.array);
    if (!bases) return base;
    const uintptr_t list = bases + base * layout.stride + layout.list;
    const auto used = *reinterpret_cast<const uint64_t*>(list + 8);
    const auto capacity = *reinterpret_cast<const uint64_t*>(list + 16);
    if (used < capacity) return base;
    const auto allocator = *reinterpret_cast<const uintptr_t*>(list + 32);
    return (allocator & ~uintptr_t{1}) == 0 ? count : base;
}

} // namespace kc::registry::altar_ui
