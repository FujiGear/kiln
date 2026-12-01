// SPDX-License-Identifier: MIT
// Native descriptor copy, ordered tint rules and owner lifetime; no game executable runs.
static uint32_t tint_seen, tint_units, tint_player, tint_screen;
static void game_tint_options(void* out, void* descriptor, void*, void*) {
    std::memcpy(static_cast<uint8_t*>(out) + 0x30, static_cast<uint8_t*>(descriptor) + 0x48, 8);
}
static KilnResult KILN_CALL tint_rule(const KilnUiItemView* v, uint32_t* rgba, void* user) {
    if (v->size < sizeof *v) return KILN_ERR_INVALID_ARGUMENT;  // same guard as the managed bridge
    tint_seen = v->item; tint_units = v->units_per_charge; tint_player = v->local_player; tint_screen = v->screen.size;
    *rgba = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(user));
    return KILN_OK;
}
static void native_tints_tests() {
    fake::reset(); prime_bars();
    fake::rows.insert("ui.slots.tint");
    fake::symbols["ui/SlotAppearance"] = 0x140d1a430;
    fake::constants["ui/slot.tint"] = 0x48;           // client 26430625: the colour pair at +0x48
    fake::constants["ui/slot.appearanceEnd"] = 0x8c;  // and the descriptor read through +0x90
    set_installer(kListTints, &install_tints);
    env().call_tint = [](KilnUiTintFn fn, const KilnUiItemView* v, uint32_t* rgba, void* u, KilnResult* rc) {
        try { *rc = fn(v, rgba, u); return true; } catch (...) { return false; }
    };
    const auto* t = tints_table();
    auto owner = fake::owner("mod:tint");
    auto r = reg_record();
    CHECK(t->subscribe(owner, 0, &tint_rule, reinterpret_cast<void*>(0x12345678), &r) == KILN_OK && r.ok,
          "native tint: registration installs its own capability and hook");
    g_tint_next = &game_tint_options;
    uint8_t view[0x48]{}; fill_view_bytes(view, 0x5000, 2, 0xAA, 4, 900, 0, 0);
    uint8_t descriptor[0x90]{}; put(descriptor, 0, addr(view));
    put(descriptor, 0x48, uint32_t{0xff112233}); put(descriptor, 0x4c, 0.75f);
    uint8_t before[0x90]; std::memcpy(before, descriptor, sizeof before);
    uint8_t output[0x98]{};
    tint_seen = 0; hk_tint_options(output, descriptor, nullptr, nullptr);
    uint32_t packed; std::memcpy(&packed, output + 0x30, 4);
    CHECK(packed == 0x78563412 && tint_seen == 0xAA,
          "native tint: canonical RGBA becomes game ABGR on the native background, with copied item identity");
    CHECK(tint_units == 64 && tint_player == 77 && tint_screen == sizeof(KilnUiScreen),
          "native tint: charge divisor, player and screen metadata follow the normal item-view contract");
    CHECK(std::memcmp(before, descriptor, sizeof before) == 0 && *reinterpret_cast<float*>(output + 0x34) == 0.75f,
          "native tint: no borrowed game memory changes and the game's colour strength survives");
    auto other = fake::owner("mod:later"); auto later = reg_record();
    t->subscribe(other, 0, &tint_rule, reinterpret_cast<void*>(0xAABBCCDD), &later);
    hk_tint_options(output, descriptor, nullptr, nullptr); std::memcpy(&packed, output + 0x30, 4);
    CHECK(packed == 0xDDCCBBAA, "native tint: later rules win deterministically");
    fake::revoke(other); owner_retired(other);
    hk_tint_options(output, descriptor, nullptr, nullptr); std::memcpy(&packed, output + 0x30, 4);
    CHECK(packed == 0x78563412, "native tint: a retiring owner's tint stops before its callback can run");
    t->unsubscribe(r.handle);
    hk_tint_options(output, descriptor, nullptr, nullptr); std::memcpy(&packed, output + 0x30, 4);
    CHECK(packed == 0xff112233, "native tint: removing all rules restores vanilla without a write-back");
    r = reg_record();
    CHECK(t->subscribe(0, 0, &tint_rule, nullptr, &r) == KILN_ERR_INVALID_ARGUMENT && !r.ok,
          "native tint: owner zero is refused");
}

// Client 27054636: the slot descriptor has a field more before the colour. SlotAppearance reads the colour pair at
// +0x50 and the descriptor through +0x98 (its furthest read a u32 at +0x94); both come from sigdb per build
// (@ui/SlotAppearance.fields). The copy the game gets must hold every byte it reads, and the tint lands where it reads.
static uint32_t tint_game_before, tint_game_end;
static void game_tint_options_27054636(void* out, void* descriptor, void*, void*) {
    std::memcpy(static_cast<uint8_t*>(out) + 0x30, static_cast<uint8_t*>(descriptor) + 0x50, 8);
    std::memcpy(&tint_game_before, static_cast<uint8_t*>(descriptor) + 0x48, 4);
    std::memcpy(&tint_game_end, static_cast<uint8_t*>(descriptor) + 0x94, 4);
}
static bool tint_installs_with(int64_t tint, int64_t end) {
    fake::reset(); prime_bars();
    fake::rows.insert("ui.slots.tint");
    fake::symbols["ui/SlotAppearance"] = 0x140d32220;
    if (tint >= 0) fake::constants["ui/slot.tint"] = tint;
    if (end >= 0) fake::constants["ui/slot.appearanceEnd"] = end;
    set_installer(kListTints, &install_tints);
    env().call_tint = [](KilnUiTintFn fn, const KilnUiItemView* v, uint32_t* rgba, void* u, KilnResult* rc) {
        try { *rc = fn(v, rgba, u); return true; } catch (...) { return false; }
    };
    auto r = reg_record();
    tints_table()->subscribe(fake::owner("mod:tint-build"), 0, &tint_rule, reinterpret_cast<void*>(0x12345678), &r);
    return r.ok != 0;
}
static void native_tints_build_tests() {
    CHECK(tint_installs_with(0x50, 0x94), "native tint 27054636: installs with the build's colour and extent");
    g_tint_next = &game_tint_options_27054636;
    uint8_t view[0x48]{}; fill_view_bytes(view, 0x5000, 2, 0xAA, 4, 900, 0, 0);
    uint8_t descriptor[0x98]{}; put(descriptor, 0, addr(view));
    put(descriptor, 0x48, uint32_t{0xdeadbeef});  // the field before the colour now
    put(descriptor, 0x50, uint32_t{0xff112233}); put(descriptor, 0x54, 0.5f);
    put(descriptor, 0x94, uint32_t{0x5a5a5a5a});  // the furthest u32 SlotAppearance reads
    uint8_t before[0x98]; std::memcpy(before, descriptor, sizeof before);
    uint8_t output[0x98]{};
    tint_seen = 0; tint_game_before = tint_game_end = 0;
    hk_tint_options(output, descriptor, nullptr, nullptr);
    uint32_t packed; std::memcpy(&packed, output + 0x30, 4);
    CHECK(packed == 0x78563412 && tint_seen == 0xAA, "native tint 27054636: the tint is in the colour the game reads (+0x50)");
    CHECK(tint_game_before == 0xdeadbeef && *reinterpret_cast<float*>(output + 0x34) == 0.5f,
          "native tint 27054636: the field before the colour and the strength reach the game unchanged");
    CHECK(tint_game_end == 0x5a5a5a5a, "native tint 27054636: the copy covers the descriptor through its furthest read");
    CHECK(std::memcmp(before, descriptor, sizeof before) == 0, "native tint 27054636: no borrowed game memory changes");
    CHECK(!tint_installs_with(-1, 0x94) && !tint_installs_with(0x50, -1),
          "native tint: refused when the build's colour or extent did not resolve");
    CHECK(!tint_installs_with(0x4, 0x94), "native tint: refused when the colour overlaps the view pointer");
    CHECK(!tint_installs_with(0x94, 0x90), "native tint: refused when the colour pair lies past the game's reads");
    CHECK(!tint_installs_with(0x50, 0x1000), "native tint: refused when the descriptor is larger than Kiln's copy");
}
