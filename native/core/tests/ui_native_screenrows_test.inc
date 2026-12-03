// SPDX-License-Identifier: MIT
// kiln.ui.screenrows (ui_native_screenrows.cpp, 0.2.0-dev.32.15, EMBER #14b) on fakes: screens come from sigdb's
// feature list (ui.screen_rows.<name>), their sites and value recipe from fake symbols and constants, the screen the
// game shows from fake game memory (UiApp -> data -> state -> play). Fail closed with a reason per screen (no verified
// build record, feature off, unknown HudScreenType, a recipe that does not fit, a refused hook); one hook per shared
// address; rows drawn only on the screen the game shows, in owner order, at most ROWS_MAX of a kind; refusals of
// set_rows; presses for the row's owner only; owner retirement; a fault turns its screen off.
// (this file is included inside a namespace of ui_values_test.cpp)
namespace srtest {

std::set<std::string> open;
std::vector<std::string> features;
std::map<std::string, int64_t> huds;
struct MidU {
    uintptr_t target;
    std::string label;
    KilnMidFn fn;
    void* user;
};
std::vector<MidU> mids;
KilnResult hook_rc = KILN_OK;
struct Value {
    std::string label, value, next;
    const char *label_p, *next_p;
    uint64_t label_fnv, next_fnv;
    uintptr_t frame_fn, width_fn, row_fn, end_fn;
    int64_t node;
    float width;
};
std::vector<Value> values;
struct Action {
    uintptr_t entry;
    std::string label;
};
std::vector<Action> actions;
std::set<std::string> pressed;  // labels whose entry reports an activation
bool value_faults = false, action_faults = false;

// the game's memory: UiApp (a global holding the app) -> app + data -> data -> state; state + ui_state; state + play
// -> play; play + hud (constants below; any numbers do, they are the fake build's)
alignas(16) uint8_t app[0x40], data_cell[8], state[0x40], play[0x80];
uintptr_t ui_app = 0;
float block_width = 180.0f;
constexpr int64_t kData = 0x10, kState = 0x18, kUiState = 0x8, kHud = 0x40;
constexpr uintptr_t kValuesBefore = 0x7000, kValuesAfter = 0x7010, kMainBefore = 0x7100, kMainAfter = 0x7110,
                    kUpgradeAfter = 0x7210, kDeactivateBefore = 0x7300;
constexpr uintptr_t kFrameFn = 0x9001, kWidthFn = 0x9002, kRowFn = 0x9003, kEndFn = 0x9004, kEntryFn = 0x9100;
constexpr int64_t kFlameAltar = 12, kAltarUpgrade = 13, kAltarDeactivate = 15;

void set_hud(int64_t hud, uint8_t ui_state = KILN_UI_STATE_PLAY) {
    std::memset(app, 0, sizeof app);
    const auto d = reinterpret_cast<uintptr_t>(data_cell);
    std::memcpy(app + kData, &d, sizeof d);
    const auto s = reinterpret_cast<uintptr_t>(state);
    std::memcpy(data_cell, &s, sizeof s);
    state[kUiState] = ui_state;
    const auto p = reinterpret_cast<uintptr_t>(play);
    std::memcpy(state + kState, &p, sizeof p);
    play[kHud] = static_cast<uint8_t>(hud);
    ui_app = reinterpret_cast<uintptr_t>(app);
}

void define(const std::string& screen, const std::map<std::string, uintptr_t>& sites, bool recipe) {
    features.push_back("ui.screen_rows." + screen);
    open.insert("ui.screen_rows." + screen);
    for (const auto& [k, v] : sites) fake::symbols["ui/screen_rows." + screen + "." + k] = v;
    if (!recipe) return;
    const std::string p = "ui/screen_rows." + screen + ".";
    fake::symbols[p + "ValueFrame"] = kFrameFn;
    fake::symbols[p + "ValueWidth"] = kWidthFn;
    fake::symbols[p + "value_width"] = reinterpret_cast<uintptr_t>(&block_width);
    fake::symbols[p + "ValueRow"] = kRowFn;
    fake::symbols[p + "ValueEnd"] = kEndFn;
    fake::constants[p + "value_frame"] = 1072;
    fake::constants[p + "value_node"] = 1080;
}

void prime() {
    fake::reset();
    screenrows_reset_for_tests();
    open.clear();
    features = {"ui.game_hints", "ui.screen_rows.Bad.name"};  // not screens: another feature, a dotted suffix
    huds = {{"FlameAltar", kFlameAltar}, {"AltarUpgrade", kAltarUpgrade}, {"AltarDeactivate", kAltarDeactivate}};
    mids.clear();
    hook_rc = KILN_OK;
    values.clear();
    actions.clear();
    pressed.clear();
    value_faults = action_faults = false;
    block_width = 180.0f;
    set_hud(kFlameAltar);
    fake::symbols["ui/UiApp"] = reinterpret_cast<uintptr_t>(&ui_app);
    fake::symbols["ui/SystemMenuEntry"] = kEntryFn;
    fake::constants["ui/ui.data"] = kData;
    fake::constants["ui/state.play"] = kState;
    fake::constants["ui/state.ui_state"] = kUiState;
    fake::constants["ui/play.hud_screen"] = kHud;
    define("FlameAltar", {{"values.before", kValuesBefore}, {"values.after", kValuesAfter},
                          {"actions.before", kMainBefore}, {"actions.after", kMainAfter}}, true);
    // as sigdb has it: the upgrade page's action rows go after its Upgrade button only (a Before row that goes would
    // hand that frame's press to Upgrade, which spends materials)
    define("AltarUpgrade", {{"values.before", kValuesBefore}, {"values.after", kValuesAfter},
                            {"actions.after", kUpgradeAfter}}, true);
    Env& e = env();
    e.feature_open = [](const char* n) { return open.count(n) != 0; };
    e.features = [] { return features; };
    e.hud_value = [](const char* n) -> int64_t {
        const auto it = huds.find(n);
        return it == huds.end() ? -1 : it->second;
    };
    e.hook_mid_user = [](uintptr_t t, const char* label, KilnMidFn fn, void* user) {
        if (hook_rc == KILN_OK) mids.push_back({t, label, fn, user});
        return hook_rc;
    };
    e.draw_screen_value = [](const ScreenValueDraw* d) {
        if (value_faults) return false;
        values.push_back({std::string(d->label.p, d->label.n), std::string(d->value.p, d->value.n),
                          std::string(d->next.p, d->next.n), d->label.p, d->next.p, d->label.fnv, d->next.fnv,
                          d->frame_fn, d->width_fn, d->row_fn, d->end_fn, d->node, d->width});
        return true;
    };
    e.draw_screen_action = [](uintptr_t entry, const text::GameText* label, bool* p) {
        if (action_faults) return false;
        actions.push_back({entry, std::string(label->p, label->n)});
        *p = pressed.count(actions.back().label) != 0;
        return true;
    };
}

const KilnUiScreenRowsApi* SR() { return screenrows_table(); }

std::vector<KilnUiScreenRowsScreen> prepare(KilnResult* rc = nullptr, uint32_t flags = KILN_UI_SCREENROWS_INSTALL) {
    KilnUiScreenRowsScreen s[KILN_UI_SCREENROWS_SCREENS_MAX] = {};
    uint32_t n = 0;
    const KilnResult r = SR()->prepare(flags, s, KILN_UI_SCREENROWS_SCREENS_MAX, &n);
    if (rc) *rc = r;
    return std::vector<KilnUiScreenRowsScreen>(s, s + std::min<uint32_t>(n, KILN_UI_SCREENROWS_SCREENS_MAX));
}
const KilnUiScreenRowsScreen* find(const std::vector<KilnUiScreenRowsScreen>& all, const char* name) {
    for (const auto& s : all)
        if (std::strcmp(s.name, name) == 0) return &s;
    return nullptr;
}

KilnUiScreenRow row(uint64_t key, uint32_t kind, uint32_t place, const char* label, const char* value = "",
                    const char* next = "") {
    KilnUiScreenRow r{};
    r.key = key;
    r.kind = kind;
    r.place = place;
    r.label_len = static_cast<uint32_t>(std::strlen(label));
    r.value_len = static_cast<uint32_t>(std::strlen(value));
    r.next_len = static_cast<uint32_t>(std::strlen(next));
    std::memcpy(r.label, label, r.label_len);
    std::memcpy(r.value, value, r.value_len);
    std::memcpy(r.next, next, r.next_len);
    return r;
}

// The game reaches a hooked site: every mid on that address runs (kiln.hooks' chain).
void reach(uintptr_t at) {
    KilnRegisters r{};
    for (const auto& m : mids)
        if (m.target == at) m.fn(&r, m.user);
}

}  // namespace srtest

void native_screenrows_tests() {
    using namespace srtest;
    const uint32_t V = KILN_UI_SCREENROW_VALUE, A = KILN_UI_SCREENROW_ACTION, B = KILN_UI_SCREENROW_BEFORE,
                   F = KILN_UI_SCREENROW_AFTER;
    CHECK(SR()->header.size == sizeof(KilnUiScreenRowsApi) && SR()->header.version == KILN_UI_SCREENROWS_VERSION,
          "screenrows: the table's header\n");

    // ---- fail closed, per screen, with reasons ----
    prime();
    fake::layout_supported = false;
    auto all = prepare();
    CHECK(all.size() == 2 && find(all, "FlameAltar") && find(all, "AltarUpgrade") && !find(all, "Bad.name") &&
              !all[0].ready && !all[1].ready && std::strstr(all[0].reason, "verified build record") && mids.empty(),
          "screenrows: without a verified build record no screen is ready and nothing is hooked\n");
    CHECK(std::count(fake::rows_off.begin(), fake::rows_off.end(), std::string("ui.screen_rows.FlameAltar")) == 1 &&
              std::count(fake::rows_off.begin(), fake::rows_off.end(), std::string("ui.screen_rows.AltarUpgrade")) == 1,
          "screenrows: each screen's own row goes off\n");

    prime();
    open.erase("ui.screen_rows.AltarUpgrade");
    all = prepare();
    const auto* up = find(all, "AltarUpgrade");
    const auto* fa = find(all, "FlameAltar");
    CHECK(fa && fa->ready && up && !up->ready && std::strstr(up->reason, "sigdb feature") && up->kinds == 0,
          "screenrows: a screen whose feature is off is not ready; the other one is\n");
    CHECK(fa && fa->hud == kFlameAltar && fa->kinds == (V | KILN_UI_SCREENROW_NEXT | A) && fa->value_places == (B | F) &&
              fa->action_places == (B | F) && fa->max_rows == KILN_UI_SCREENROWS_ROWS_MAX && fa->reason[0] == 0,
          "screenrows: a ready screen reports its HudScreenType, kinds and places\n");
    CHECK(mids.size() == 4, "screenrows: the ready screen's four sites are hooked (%zu)\n", mids.size());

    prime();
    all = prepare(nullptr, 0);
    fa = find(all, "FlameAltar");
    CHECK(fa && !fa->ready && fa->kinds == (V | KILN_UI_SCREENROW_NEXT | A) && fa->reason[0] == 0 && mids.empty(),
          "screenrows: resolving alone (any thread) reports what a screen offers and hooks nothing\n");
    auto early = row(1, V, F, "Early", "1");
    CHECK(SR()->set_rows(fake::owner("mod:early"), kFlameAltar, &early, 1) == KILN_ERR_UNAVAILABLE,
          "screenrows: rows wait for the hooks\n");
    all = prepare();
    CHECK(find(all, "FlameAltar")->ready && mids.size() == 5, "screenrows: installing hooks the resolved screens\n");

    prime();
    huds.erase("AltarUpgrade");
    all = prepare();
    up = find(all, "AltarUpgrade");
    CHECK(up && !up->ready && up->hud == -1 && up->kinds == (V | KILN_UI_SCREENROW_NEXT | A) && up->reason[0] == 0 &&
              mids.size() == 4,
          "screenrows: a screen kiln.types does not know yet reports what it offers, unhooked, and waits (hud -1)\n");
    CHECK(std::count(fake::rows_off.begin(), fake::rows_off.end(), std::string("ui.screen_rows.AltarUpgrade")) == 0,
          "screenrows: waiting for kiln.types does not lower the screen's row\n");
    huds["AltarUpgrade"] = kAltarUpgrade;
    all = prepare();
    up = find(all, "AltarUpgrade");
    CHECK(up && up->ready && up->hud == kAltarUpgrade && up->value_places == (B | F) && up->action_places == F,
          "screenrows: prepared again once kiln.types knows it; the upgrade page's actions go after only\n");
    std::set<uintptr_t> targets;
    for (const auto& m : mids) targets.insert(m.target);
    CHECK(mids.size() == 5 && targets.size() == 5,
          "screenrows: the stat list both pages share is hooked once (%zu hooks)\n", mids.size());

    prime();
    fake::constants.erase("ui/screen_rows.AltarUpgrade.value_node");
    fake::constants["ui/screen_rows.FlameAltar.value_node"] = 1072 + 0x80;
    block_width = 0;
    all = prepare();
    CHECK(!find(all, "FlameAltar")->ready && std::strstr(find(all, "FlameAltar")->reason, "frame buffer") &&
              !find(all, "AltarUpgrade")->ready && std::strstr(find(all, "AltarUpgrade")->reason, "recipe"),
          "screenrows: a recipe that does not resolve or does not fit Kiln's frame leaves its screen off\n");
    prime();
    block_width = 0;
    all = prepare();
    CHECK(!find(all, "FlameAltar")->ready && std::strstr(find(all, "FlameAltar")->reason, "width"),
          "screenrows: a block width that is no width leaves the screen off\n");
    prime();
    fake::symbols.erase("ui/SystemMenuEntry");
    fake::constants.erase("ui/play.hud_screen");
    all = prepare();
    CHECK(!find(all, "FlameAltar")->ready && std::strstr(find(all, "FlameAltar")->reason, "ui/play.hud_screen"),
          "screenrows: without the screen the game shows no screen draws\n");
    prime();
    hook_rc = KILN_ERR_UNAVAILABLE;
    all = prepare();
    CHECK(!find(all, "FlameAltar")->ready && std::strstr(find(all, "FlameAltar")->reason, "refused"),
          "screenrows: a refused hook leaves the screen off\n");
    prime();
    fake::client_side = false;
    KilnResult rc = KILN_OK;
    prepare(&rc);
    uint32_t count = 0;
    CHECK(rc == KILN_ERR_UNAVAILABLE && SR()->prepare(0, nullptr, 1, &count) == KILN_ERR_INVALID_ARGUMENT &&
              SR()->prepare(0, nullptr, 0, nullptr) == KILN_ERR_INVALID_ARGUMENT &&
              SR()->prepare(2, nullptr, 0, &count) == KILN_ERR_INVALID_ARGUMENT,
          "screenrows: prepare on a server, and its arguments\n");

    // ---- set_rows refusals ----
    prime();
    define("AltarDeactivate", {{"actions.before", kDeactivateBefore}}, false);
    all = prepare();
    const auto* de = find(all, "AltarDeactivate");
    CHECK(de && de->ready && de->kinds == A && de->value_places == 0 && de->action_places == B,
          "screenrows: a screen with only an action site offers only actions, before\n");
    const KilnOwner mod = fake::owner("mod:ember");
    const KilnOwner other = fake::owner("mod:other");
    auto ok = row(1, V, F, "Embers", "12");
    auto bad = ok;
    bad.label_len = 0;
    CHECK(SR()->set_rows(mod, kFlameAltar, &bad, 1) == KILN_ERR_INVALID_ARGUMENT, "screenrows: an empty label\n");
    bad = row(1, V, F, "\xff\xfe");
    CHECK(SR()->set_rows(mod, kFlameAltar, &bad, 1) == KILN_ERR_INVALID_ARGUMENT, "screenrows: a label not UTF-8\n");
    bad = ok;
    bad.label_len = KILN_UI_SCREENROWS_TEXT + 1;
    CHECK(SR()->set_rows(mod, kFlameAltar, &bad, 1) == KILN_ERR_INVALID_ARGUMENT, "screenrows: a label too long\n");
    bad = ok;
    bad.kind = 3;
    CHECK(SR()->set_rows(mod, kFlameAltar, &bad, 1) == KILN_ERR_INVALID_ARGUMENT, "screenrows: an unknown kind\n");
    bad = ok;
    bad.place = 3;
    CHECK(SR()->set_rows(mod, kFlameAltar, &bad, 1) == KILN_ERR_INVALID_ARGUMENT, "screenrows: an unknown place\n");
    bad = ok;
    bad.tooltip_len = KILN_UI_SCREENROWS_TEXT + 1;
    CHECK(SR()->set_rows(mod, kFlameAltar, &bad, 1) == KILN_ERR_INVALID_ARGUMENT, "screenrows: a tooltip too long\n");
    bad = ok;
    bad.tooltip_len = 3;
    std::memcpy(bad.tooltip, "Tip", 3);
    CHECK(SR()->set_rows(mod, kFlameAltar, &bad, 1) == KILN_ERR_UNAVAILABLE,
          "screenrows: a tooltip on a screen whose rows have none\n");
    bad = row(1, A, F, "Go", "value");
    CHECK(SR()->set_rows(mod, kFlameAltar, &bad, 1) == KILN_ERR_INVALID_ARGUMENT, "screenrows: an action with a value\n");
    CHECK(SR()->set_rows(mod, kFlameAltar, nullptr, 1) == KILN_ERR_INVALID_ARGUMENT, "screenrows: rows NULL\n");
    std::vector<KilnUiScreenRow> nine(KILN_UI_SCREENROWS_ROWS_MAX + 1, ok);
    CHECK(SR()->set_rows(mod, kFlameAltar, nine.data(), static_cast<uint32_t>(nine.size())) == KILN_ERR_BUFFER_TOO_SMALL,
          "screenrows: more than ROWS_MAX rows of a kind\n");
    CHECK(SR()->set_rows(mod, 99, &ok, 1) == KILN_ERR_UNAVAILABLE, "screenrows: no such screen\n");
    CHECK(SR()->set_rows(mod, kAltarDeactivate, &ok, 1) == KILN_ERR_UNAVAILABLE,
          "screenrows: a value row on a screen without values\n");
    auto after = row(2, A, F, "Later");
    CHECK(SR()->set_rows(mod, kAltarDeactivate, &after, 1) == KILN_ERR_UNAVAILABLE,
          "screenrows: a place the screen does not offer\n");
    auto upgrade_before = row(3, A, B, "Ahead of Upgrade");
    CHECK(SR()->set_rows(mod, kAltarUpgrade, &upgrade_before, 1) == KILN_ERR_UNAVAILABLE &&
              SR()->set_rows(mod, kAltarUpgrade, &after, 1) == KILN_OK && SR()->set_rows(mod, kAltarUpgrade, nullptr, 0) == KILN_OK,
          "screenrows: the upgrade page takes action rows after its button, not before\n");
    const KilnOwner gone = fake::owner("mod:gone");
    fake::revoke(gone);
    CHECK(SR()->set_rows(gone, kFlameAltar, &ok, 1) == KILN_ERR_REVOKED, "screenrows: a retired owner\n");

    // ---- the draw: only on the screen the game shows, owner order, the cap ----
    std::vector<KilnUiScreenRow> mine = {row(10, V, B, "Ember level", "3", "4"), row(11, V, F, "Embers", "120"),
                                         row(12, A, F, "Kindle"), row(13, A, B, "Stoke")};
    CHECK(SR()->set_rows(mod, kFlameAltar, mine.data(), 4) == KILN_OK, "screenrows: a mod sets four rows\n");
    mine[1].label[0] = 'X';  // the caller's buffer changes after the call: Kiln drew its own copy
    auto up_row = row(20, V, F, "Upgrade cost", "5 embers", "");
    CHECK(SR()->set_rows(mod, kAltarUpgrade, &up_row, 1) == KILN_OK, "screenrows: a row on the upgrade page\n");
    set_hud(kFlameAltar);
    reach(kValuesBefore);
    CHECK(values.size() == 1 && values[0].label == "Ember level" && values[0].value == "3" && values[0].next == "4" &&
              values[0].frame_fn == kFrameFn && values[0].width_fn == kWidthFn && values[0].row_fn == kRowFn &&
              values[0].end_fn == kEndFn && values[0].node == 8 && values[0].width == 180.0f,
          "screenrows: before the game's blocks, the main page's value row with the screen's recipe\n");
    CHECK(values.size() == 1 && values[0].label_p != mine[0].label &&
              values[0].label_fnv == text::fnv64("Ember level", 11) && values[0].next_fnv == text::fnv64("4", 1),
          "screenrows: the game gets Kiln's copies with their hashes\n");
    reach(kValuesAfter);
    CHECK(values.size() == 2 && values[1].label == "Embers" && values[1].value == "120" && values[1].next.empty() &&
              values[1].next_fnv == text::fnv64("", 0),
          "screenrows: after the game's blocks; an empty next stays empty\n");
    reach(kMainBefore);
    reach(kMainAfter);
    CHECK(actions.size() == 2 && actions[0].label == "Stoke" && actions[1].label == "Kindle" && actions[0].entry == kEntryFn,
          "screenrows: action rows among the main page's entries, each at its place\n");
    reach(kUpgradeAfter);
    CHECK(actions.size() == 2, "screenrows: the upgrade page's sites draw nothing while the main page shows\n");
    set_hud(kAltarUpgrade);
    values.clear();
    reach(kValuesBefore);
    reach(kValuesAfter);
    CHECK(values.size() == 1 && values[0].label == "Upgrade cost",
          "screenrows: the shared stat list draws the upgrade page's rows while it shows\n");
    set_hud(kAltarDeactivate);
    values.clear();
    reach(kValuesBefore);
    reach(kValuesAfter);
    CHECK(values.empty(), "screenrows: another screen on the shared list draws no row\n");
    set_hud(kFlameAltar, static_cast<uint8_t>(KILN_UI_STATE_PLAY + 1));
    reach(kValuesBefore);
    CHECK(values.empty(), "screenrows: outside play nothing is drawn\n");

    set_hud(kFlameAltar);
    std::vector<KilnUiScreenRow> six, four;
    for (int i = 0; i < 6; ++i) six.push_back(row(100 + i, V, F, ("a" + std::to_string(i)).c_str(), "1"));
    for (int i = 0; i < 4; ++i) four.push_back(row(200 + i, V, F, ("b" + std::to_string(i)).c_str(), "2"));
    CHECK(SR()->set_rows(mod, kFlameAltar, six.data(), 6) == KILN_OK &&
              SR()->set_rows(other, kFlameAltar, four.data(), 4) == KILN_OK,
          "screenrows: two mods' rows\n");
    values.clear();
    reach(kValuesAfter);
    CHECK(values.size() == KILN_UI_SCREENROWS_ROWS_MAX && values[0].label == "a0" && values[5].label == "a5" &&
              values[6].label == "b0" && values[7].label == "b1",
          "screenrows: the first owner first, at most ROWS_MAX of a kind on a screen\n");

    // ---- presses: the row's owner only ----
    auto go = row(300, A, F, "Go");
    CHECK(SR()->set_rows(other, kFlameAltar, &go, 1) == KILN_OK, "screenrows: another set replaces the owner's last\n");
    values.clear();
    reach(kValuesAfter);
    CHECK(values.size() == 6, "screenrows: the replaced set's value rows are gone\n");
    pressed = {"Go"};
    fake::screen.frame = 40;
    actions.clear();
    reach(kMainAfter);  // "Go" takes the place "Kindle" had (the mod's six value rows replaced its set): not counted
    KilnUiScreenRowPress presses[4] = {};
    uint32_t n = 9;
    CHECK(actions.size() == 1 && SR()->take_presses(other, presses, 4, &n) == KILN_OK && n == 0,
          "screenrows: a press in the frame a row takes its place is not counted\n");
    fake::screen.frame = 41;
    actions.clear();
    reach(kMainAfter);
    CHECK(SR()->take_presses(mod, presses, 4, &n) == KILN_OK && n == 0, "screenrows: no press for another mod\n");
    CHECK(SR()->take_presses(other, presses, 4, &n) == KILN_OK && n == 1 && presses[0].key == 300 &&
              presses[0].hud == kFlameAltar && presses[0].frame == 42,
          "screenrows: the press goes to the row's owner with its key, screen and frame\n");
    CHECK(SR()->take_presses(other, presses, 4, &n) == KILN_OK && n == 0, "screenrows: a press is taken once\n");
    for (int i = 0; i < 40; ++i) reach(kMainAfter);
    CHECK(SR()->take_presses(other, presses, 4, &n) == KILN_OK && n == 4 &&
              SR()->take_presses(other, nullptr, 0, &n) == KILN_OK && n == 0 &&
              SR()->take_presses(other, nullptr, 1, &n) == KILN_ERR_INVALID_ARGUMENT,
          "screenrows: presses wait in a bounded queue, taken up to the capacity\n");

    // ---- retirement, then a fault ----
    fake::revoke(mod);
    values.clear();
    actions.clear();
    reach(kValuesBefore);
    reach(kValuesAfter);
    reach(kMainBefore);
    CHECK(values.empty() && actions.empty(), "screenrows: a retired owner's rows go\n");
    CHECK(SR()->set_rows(other, kFlameAltar, four.data(), 4) == KILN_OK, "screenrows: the other mod sets value rows\n");
    value_faults = true;
    reach(kValuesAfter);
    all = prepare();
    CHECK(!find(all, "FlameAltar")->ready && std::strstr(find(all, "FlameAltar")->reason, "faulted") &&
              find(all, "AltarUpgrade")->ready && SR()->set_rows(other, kFlameAltar, four.data(), 4) == KILN_ERR_UNAVAILABLE,
          "screenrows: a fault while drawing turns only that screen off\n");
    value_faults = false;
    values.clear();
    reach(kValuesAfter);
    CHECK(values.empty(), "screenrows: a screen turned off draws no more\n");
    CHECK(SR()->set_rows(other, kFlameAltar, nullptr, 0) == KILN_OK && sr::g_rows.load() == 0 &&
              SR()->set_rows(other, kAltarUpgrade, nullptr, 0) == KILN_OK && SR()->set_rows(other, 99, nullptr, 0) == KILN_OK,
          "screenrows: count 0 clears an owner's rows, also on a screen turned off (nothing left to draw)\n");

    // ---- presses count only for a row that stood in the same place the frame before ----
    // The game knows an entry by its place among its parent's children and reads an activation from the place's last
    // layout: in the frame a row comes or moves, its place may still hold a press aimed at what stood there before.
    prime();
    prepare();
    const KilnOwner a = fake::owner("mod:a"), b = fake::owner("mod:b");
    auto press_count = [&](KilnOwner o) {
        KilnUiScreenRowPress got[8] = {};
        uint32_t c = 0;
        SR()->take_presses(o, got, 8, &c);
        return c;
    };
    auto frame_at = [&](uint64_t f, std::initializer_list<uintptr_t> sites) {
        fake::screen.frame = f;
        actions.clear();
        for (uintptr_t at : sites) reach(at);
    };
    set_hud(kFlameAltar);
    auto keep = row(1, A, F, "Keep");
    CHECK(SR()->set_rows(a, kFlameAltar, &keep, 1) == KILN_OK, "screenrows: an action row after the game's entries\n");
    pressed = {"Keep", "New", "Ahead"};
    frame_at(10, {kMainBefore, kMainAfter});
    CHECK(actions.size() == 1 && press_count(a) == 0, "screenrows: a row's first frame counts no press\n");
    frame_at(11, {kMainBefore, kMainAfter});
    CHECK(press_count(a) == 1, "screenrows: the next frame, in the same place, the press counts\n");
    std::vector<KilnUiScreenRow> two = {row(2, A, F, "New"), row(1, A, F, "Keep")};
    CHECK(SR()->set_rows(a, kFlameAltar, two.data(), 2) == KILN_OK, "screenrows: a row comes before it\n");
    frame_at(12, {kMainBefore, kMainAfter});
    CHECK(actions.size() == 2 && actions[0].label == "New" && press_count(a) == 0,
          "screenrows: a row that came, and the row it moved, count no press in that frame\n");
    frame_at(13, {kMainBefore, kMainAfter});
    CHECK(press_count(a) == 2, "screenrows: both count once they stayed a frame\n");
    two = {row(1, A, F, "Keep"), row(2, A, F, "New")};
    CHECK(SR()->set_rows(a, kFlameAltar, two.data(), 2) == KILN_OK, "screenrows: the rows swap places\n");
    frame_at(14, {kMainBefore, kMainAfter});
    CHECK(press_count(a) == 0, "screenrows: rows that swapped places count no press in that frame\n");
    frame_at(15, {kMainBefore, kMainAfter});
    CHECK(press_count(a) == 2, "screenrows: settled again\n");
    auto ahead = row(7, A, B, "Ahead");
    CHECK(SR()->set_rows(b, kFlameAltar, &ahead, 1) == KILN_OK, "screenrows: another mod's row before the game's entries\n");
    frame_at(16, {kMainBefore, kMainAfter});
    CHECK(press_count(b) == 0 && press_count(a) == 0,
          "screenrows: a row that came before the entries moved the rows after them too: no press counts\n");
    frame_at(17, {kMainBefore, kMainAfter});
    CHECK(press_count(b) == 1 && press_count(a) == 2, "screenrows: then each press counts for its own owner\n");
    frame_at(30, {kMainBefore, kMainAfter});
    CHECK(press_count(b) == 0 && press_count(a) == 0,
          "screenrows: after frames without the screen, the first frame counts no press\n");
    frame_at(31, {kMainBefore, kMainAfter});
    CHECK(press_count(b) == 1 && press_count(a) == 2, "screenrows: and the next one does\n");
    fake::have_screen = false;  // kiln.ui's frame not known: the places alone decide
    frame_at(0, {kMainBefore, kMainAfter});
    CHECK(press_count(b) == 1 && press_count(a) == 2, "screenrows: without kiln.ui's frame, unchanged places count\n");
    fake::have_screen = true;
}
