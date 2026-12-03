// SPDX-License-Identifier: MIT
#include "../registry/altar_ui_guard.h"

#include <array>
#include <cassert>
#include <cstdio>

using kc::registry::altar_ui::Layout;
using kc::registry::altar_ui::checked_base;

int main() {
    const Layout layout{8, 16, 80, 32};
    assert(layout.valid(40, 48, 56));
    assert(!layout.valid(40, 48, 64));
    assert(!(Layout{8, 24, 80, 32}).valid(40, 48, 56));
    assert(!(Layout{8, 16, 64, 32}).valid(40, 48, 56));
    assert(!(Layout{INT64_MAX, INT64_MIN, 80, 32}).valid(40, 48, 56));

    std::array<uintptr_t, 20> bases{};
    std::array<uintptr_t, 3> ui{0, reinterpret_cast<uintptr_t>(bases.data()), 2};
    const auto state = reinterpret_cast<uintptr_t>(ui.data());
    auto* list = bases.data() + 14;  // base 1, offset 32
    list[2] = 32;
    list[1] = 31;
    assert(checked_base(layout, state, 1) == 1);
    list[1] = 32;
    assert(checked_base(layout, state, 1) == 2);
    list[4] = 1;  // a flag without an allocator
    assert(checked_base(layout, state, 1) == 2);
    list[4] = 0x1000;
    assert(checked_base(layout, state, 1) == 1);
    assert(checked_base(layout, state, 2) == 2);
    ui[1] = 0;
    assert(checked_base(layout, state, 1) == 1);
    assert(checked_base(layout, 0, 1) == 1);
    std::puts("altar UI layout and full-vector guard passed");
}
