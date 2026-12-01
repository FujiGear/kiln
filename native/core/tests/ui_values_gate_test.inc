// SPDX-License-Identifier: MIT
// Included by ui_values_test.cpp last: the Gate's records of kiln.ui.values (lane G15; ui_gate.cpp is the production
// side, Env::gate_noted here a recorder): each provider a mod registers is recorded under its owner as localUi's
// provider (action 0) with its kind's row, a Gem Forge change as gemForge (1), a close of the details window as
// closeDetails (2); the views count live providers. Without the hook (the default) nothing changes.
static std::vector<std::tuple<KilnOwner, uint32_t, std::string>> g_gate_calls;
static void gate_recorder(KilnOwner owner, uint32_t action, const char* source) {
    g_gate_calls.emplace_back(owner, action, source ? source : "");
}
static void gate_noted_tests() {
    fake::reset(); prime_bars();
    fake::rows.insert("ui.slots.tint");
    fake::symbols["ui/SlotAppearance"] = 0x140d1a430;
    fake::constants["ui/slot.tint"] = 0x48;
    fake::constants["ui/slot.appearanceEnd"] = 0x8c;
    set_installer(kListTints, &install_tints);
    g_gate_calls.clear();
    env().gate_noted = &gate_recorder;
    const uint32_t before = live_providers();
    auto owner = fake::owner("mod:gated");
    auto r = reg_record();
    CHECK(tints_table()->subscribe(owner, 0, &tint_rule, nullptr, &r) == KILN_OK && r.ok, "gate: a tint provider registers");
    CHECK(g_gate_calls.size() == 1 && std::get<0>(g_gate_calls[0]) == owner && std::get<1>(g_gate_calls[0]) == 0 &&
              std::get<2>(g_gate_calls[0]) == "ui.slots.tint",
          "gate: the provider is recorded under its mod as localUi's provider, with its kind's row");
    CHECK(live_providers() == before + 1, "gate: localUi.providers counts it");
    CHECK(T()->close_tooltip_details(owner) == KILN_OK && g_gate_calls.size() == 2 && std::get<1>(g_gate_calls[1]) == 2,
          "gate: a close of the details window is recorded as closeDetails");
    auto bad = reg_record();
    CHECK(tints_table()->subscribe(0, 0, &tint_rule, nullptr, &bad) == KILN_ERR_INVALID_ARGUMENT && g_gate_calls.size() == 2,
          "gate: a refused registration records nothing");
    tints_table()->unsubscribe(r.handle);
    CHECK(live_providers() == before, "gate: ... and an unsubscribe leaves the count");
    env().gate_noted = nullptr;
    {
        SocketsFixture f;
        g_gate_calls.clear();
        env().gate_noted = &gate_recorder;
        CHECK(T()->gemforge_sockets(f.a, 0x4) == KILN_OK && g_gate_calls.size() == 1 && std::get<1>(g_gate_calls[0]) == 1 &&
                  std::get<0>(g_gate_calls[0]) == f.a,
              "gate: a mod's Gem Forge sockets are recorded as gemForge under it");
        env().gate_noted = nullptr;
        CHECK(T()->gemforge_sockets(f.b, 0x4) == KILN_OK && g_gate_calls.size() == 1, "gate: without the hook nothing is recorded");
    }
}
