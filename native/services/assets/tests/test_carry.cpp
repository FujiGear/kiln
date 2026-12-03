// SPDX-License-Identifier: MIT
// kiln.assets on the host: an override that keeps the game's layout (KILN_ASSET_PUT_GAME_LAYOUT, carry.cpp, 0.2.0-dev.32.14)
// follows later changes of the game's own copy. The trap it closes (nyss-points): once Kiln serves an override of a game
// resource, the game reads Kiln's copy, and another writer that finds the resource through the resource service's own index
// (hosted ShroudForge's guarded write) writes a copy nobody reads. The real store (store.cpp, carry.cpp, catalog.cpp,
// util.cpp, registry.cpp) with the game faked as test_store.cpp fakes it (this file includes it, without its main). No game,
// no Wine.
//   test_carry            every case, in order
#define main store_test_main
#include "test_store.cpp"
#undef main

namespace {

constexpr uint32_t kCarryType = 0x0badc0deu;  // a made-up type: the store does not look at it
constexpr uint32_t kKnowHandle = 300, kPlainHandle = 301, kSpareHandle = 302;

std::string pattern(size_t n, char base) {  // distinct bytes, longer than any small-string buffer
    std::string s(n, '\0');
    for (size_t i = 0; i < n; ++i) s[i] = static_cast<char>(base + static_cast<char>(i % 23));
    return s;
}
std::string served(const Key& k) {  // what the game reads for the key: the served bytes for its handle
    const KilnAssetKey a = ak(k);
    const void* p = nullptr;
    size_t n = 0;
    return op_resource_data(&a, &p, &n) == KILN_OK ? std::string(static_cast<const char*>(p), n) : "<none>";
}
const void* served_ptr(const Key& k) {
    const KilnAssetKey a = ak(k);
    const void* p = nullptr;
    size_t n = 0;
    return op_resource_data(&a, &p, &n) == KILN_OK ? p : nullptr;
}
std::string& game_bytes(const Key& k) { return g_game[k].bytes; }
uint64_t bits_at(const std::string& s, size_t offset, uint32_t width) {
    uint64_t v = 0;
    std::memcpy(&v, s.data() + offset, width);
    return v;
}
CarryWrite exchange(const Key& k, const std::string& expected_full, size_t offset, uint32_t width, uint64_t desired, uint64_t* observed) {
    return carry_exchange(k, expected_full.data(), expected_full.size(), offset, width, bits_at(expected_full, offset, width), desired, observed);
}

}  // namespace

int main() {
    KilnApi api{};
    api.log = log_line;
    api.service = fake_service;
    g_api = &api;
    g_self = 1;
    g_S = 1;
    on_resource_system_ready(1);
    const Key know = key("cb1eeb8b-1111-2222-3333-444444444444", kCarryType);
    const Key plain = key("cb1eeb8b-5555-6666-7777-888888888888", kCarryType);
    const Key spare = key("cb1eeb8b-9999-aaaa-bbbb-cccccccccccc", kCarryType);
    const Key fresh = key("cb1eeb8b-dddd-eeee-ffff-000000000000", kCarryType);
    g_game[know] = {kKnowHandle, pattern(64, 'A')};
    g_game[plain] = {kPlainHandle, pattern(32, 'a')};
    g_game[spare] = {kSpareHandle, pattern(32, '0')};
    const KilnOwner content = 41, quests = 42, mod = 43;
    const uint32_t layout = KILN_ASSET_PUT_OVERRIDE | KILN_ASSET_PUT_GAME_LAYOUT;
    check(KILN_ASSET_PUT_GAME_LAYOUT == 8, "KILN_ASSET_PUT_GAME_LAYOUT is bit 8");

    // 1. Two Kiln layers, each composed over the bytes served before it: a value edit (kiln.content's registry field) and a
    //    table rebuilt past the end with its header rewritten (kiln.knowledge's auto layer for the mods' recipes).
    std::puts("-- 1: Kiln's layers of a game resource, put with KILN_ASSET_PUT_GAME_LAYOUT");
    std::string s1 = game_bytes(know);
    s1[17] = 'z';  // word 2: the registry's skill-point edit
    check(put(content, know, s1, layout) == KILN_OK && served(know) == s1, "the first layer is served");
    std::string s2 = read(know) + "TAILTAILTAILTAIL";
    s2[2] = 'h';  // word 0: the rebuilt table's header
    check(put(quests, know, s2, layout) == KILN_OK && served(know) == s2, "the second layer is served, the first beneath it");
    check(carry_tracked(know), "the key is carried");

    // 2. Another writer changes the game's own copy (a ShroudForge mod's guarded write through the resource service's index).
    std::puts("-- 2: a writer outside Kiln changes the game's copy after the layers");
    size_t mark = g_log.size();
    game_bytes(know)[9] = '1';   // word 1: no layer changed it
    game_bytes(know)[17] = '2';  // word 2: the registry's edit
    game_bytes(know)[40] = '3';  // word 5: no layer changed it
    game_bytes(know)[3] = '4';   // word 0: the auto layer's header
    const size_t carried = carry_poll();
    std::string now = served(know);
    check(carried == 2, "one pass carries the two words no layer changed (" + std::to_string(carried) + ")");
    check(now.size() == s2.size() && now[9] == '1' && now[40] == '3', "the game reads the other writer's values");
    check(now[17] == 'z' && now[3] == s2[3] && now[2] == 'h', "a word a Kiln layer changed keeps Kiln's value (Kiln's edit wins)");
    check(now.substr(64) == "TAILTAILTAILTAIL", "the layers' own data past the game copy's size is untouched");
    check(logged(mark, "carried 2", "cb1eeb8b-1111-2222-3333-444444444444"), "kiln.log names the key and the words carried");
    check(logged(mark, "keeps Kiln's value", "+0x10"), "kiln.log says a Kiln word kept its value (word 2)");
    check(logged(mark, "keeps Kiln's value", "+0x0"), "and the other (word 0)");

    // 3. The same places again: a carried word follows every later change; a Kiln word is logged once.
    std::puts("-- 3: later changes");
    mark = g_log.size();
    game_bytes(know)[9] = '5';
    game_bytes(know)[17] = '6';
    check(carry_poll() == 1 && served(know)[9] == '5' && served(know)[17] == 'z', "the next change of a carried word is carried too");
    check(!logged(mark, "keeps Kiln's value", "+0x10"), "a Kiln word's kept change is logged once");
    check(carry_poll() == 0, "nothing changed since: nothing carried");
    // a whole 8-byte scalar, written by the other writer at once
    for (size_t i = 24; i < 32; ++i) game_bytes(know)[i] = static_cast<char>('p' + (i - 24));
    check(carry_poll() == 1 && served(know).substr(24, 8) == game_bytes(know).substr(24, 8), "an 8-byte scalar arrives whole");

    // 4. carry_now: a reader about to use a range brings it in step at once (kiln.players' KnowledgePoints sum).
    std::puts("-- 4: carry_now");
    game_bytes(know)[41] = '7';
    game_bytes(know)[57] = '8';
    check(carry_now(served_ptr(know), 40, 8) == 1 && served(know)[41] == '7', "carry_now brings its range in step");
    check(served(know)[57] != '8', "and only its range");
    check(carry_now(game_bytes(know).data(), 0, 8) == 0 && carry_now(nullptr, 0, 8) == 0, "a pointer that is no carried copy: 0");
    check(carry_poll() == 1 && served(know)[57] == '8', "the pass carries the rest");

    // 5. A later Kiln layer composed over the served bytes: it claims what it changes, not the values carried before it.
    std::puts("-- 5: a later layer");
    std::string s3 = served(know);
    s3[33] = 'Q';  // word 4
    check(put(quests, know, s3, layout) == KILN_OK && served(know) == s3, "the auto layer is put again over the served bytes");
    game_bytes(know)[9] = '9';
    game_bytes(know)[33] = 'R';
    check(carry_poll() == 1 && served(know)[9] == '9' && served(know)[33] == 'Q', "a carried word stays the other writer's; the new edit is Kiln's");

    // 6. Loaded writes of Kiln's interpreter into the served copy (loaded_scalar_compare_exchange of a carried key).
    std::puts("-- 6: a scalar write into the served copy");
    uint64_t observed = 0;
    std::string before = served(know);
    check(exchange(know, before, 48, 4, 0x11223344u, &observed) == CarryWrite::written && bits_at(served(know), 48, 4) == 0x11223344u,
          "a scalar no layer changed is written into the served copy");
    check(carry_poll() == 0 && bits_at(served(know), 48, 4) == 0x11223344u, "the next pass leaves it (the game's copy did not change there)");
    check(exchange(know, served(know), 16, 1, 'x', &observed) == CarryWrite::kiln_word && served(know)[17] == 'z' && served(know)[16] != 'x',
          "a scalar in a word a Kiln layer changed: refused, Kiln's value stays");
    check(exchange(know, served(know), 64, 8, 1, &observed) == CarryWrite::outside, "a scalar past the game copy's size: refused");
    check(exchange(know, before, 48, 4, 0x55667788u, &observed) == CarryWrite::conflict && bits_at(served(know), 48, 4) == 0x11223344u,
          "a stale copy: a conflict, nothing written");
    std::string bad = served(know);
    bad[50] ^= 1;
    check(exchange(know, bad, 48, 2, 7, &observed) == CarryWrite::conflict, "a copy whose scalar differs: a conflict");
    check(exchange(plain, game_bytes(plain), 0, 4, 1, &observed) == CarryWrite::not_carried, "a key kiln.assets carries no copy of: not carried");

    // 7. The game's copy cannot be read, or moved: nothing is carried from bytes that may not be the resource's.
    std::puts("-- 7: an unreadable or moved game copy");
    g_fake_copy_faults = true;
    game_bytes(know)[10] = 'u';
    check(carry_poll() == 0 && served(know)[10] != 'u', "an unreadable copy: nothing carried");
    g_fake_copy_faults = false;
    check(carry_poll() == 1 && served(know)[10] == 'u', "carried once it reads again");

    // 8. Keys that are not carried.
    std::puts("-- 8: what is not carried");
    check(put(mod, plain, pattern(32, 'M'), KILN_ASSET_PUT_OVERRIDE) == KILN_OK && !carry_tracked(plain),
          "a mod's own replacement (no flag) is not carried");
    game_bytes(plain)[5] = '!';
    check(carry_poll() == 0 && served(plain) == pattern(32, 'M'), "the game's change does not reach the mod's bytes");
    check(put(content, fresh, pattern(16, 'N'), KILN_ASSET_PUT_NEW | KILN_ASSET_PUT_GAME_LAYOUT) == KILN_OK && !carry_tracked(fresh),
          "a new resource is not carried (the game has no copy of it)");
    check(put(content, spare, pattern(32, '0'), layout) == KILN_OK && carry_tracked(spare), "another override with the flag is carried");
    check(remove(content, spare) == KILN_OK && !carry_tracked(spare) && by_handle(kSpareHandle) == "<not served>" && read(spare) == pattern(32, '0'),
          "removed: not carried, the game's own copy is read");
    check(carry_status_json().find("cb1eeb8b-1111-2222-3333-444444444444") != std::string::npos &&
              store_status_json().find("\"carried\"") != std::string::npos,
          "status lists the carried key");

    // 9. A put of the key without the flag ends carrying for it, for the process.
    std::puts("-- 9: a put without the flag");
    mark = g_log.size();
    check(put(mod, know, pattern(80, 'K'), KILN_ASSET_PUT_OVERRIDE) == KILN_OK && !carry_tracked(know), "a mod replaces the resource: carrying ends");
    check(logged(mark, "no longer", "cb1eeb8b-1111-2222-3333-444444444444"), "kiln.log says so with the key");
    game_bytes(know)[11] = 'w';
    check(carry_poll() == 0 && served(know) == pattern(80, 'K'), "the mod's bytes are served unchanged");
    check(remove(mod, know) == KILN_OK && !carry_tracked(know), "and it stays off when the mod's item goes");

    // Review: deterministic interleavings at the fault-guarded copy seam, with no real game or timing sleeps.
    const Key race = key("aa000001-1111-2222-3333-444444444444", kCarryType);
    g_game[race] = {310, pattern(32, 'A')};
    check(put(content, race, game_bytes(race), layout) == KILN_OK, "interleaving resource served");
    game_bytes(race)[8] = '1';
    g_fake_after_copy = [&] {
        game_bytes(race)[8] = '2';
        carry_poll();
    };
    carry_poll();
    check(served(race)[8] == '2', "an older scan cannot undo a newer scan");
    game_bytes(race)[8] = '3';
    g_fake_after_copy = [&] {
        remove(content, race);
        std::string replacement = game_bytes(race);
        replacement[16] = 'K';
        put(content, race, replacement, layout);
    };
    carry_poll();
    check(served(race)[8] == '3' && served(race)[16] == 'K', "a scan cannot merge across removal and re-serve");
    remove(content, race);

    const Key moving = key("aa000002-1111-2222-3333-444444444444", kCarryType);
    g_game[moving] = {311, pattern(32, 'A')};
    put(content, moving, game_bytes(moving), layout);
    std::string moved = game_bytes(moving);
    moved[8] = 'm';
    game_bytes(moving).swap(moved);
    mark = g_log.size();
    check(carry_poll() == 0 && !carry_tracked(moving) && served(moving)[8] != 'm', "a moved copy stops carrying");
    check(logged(mark, "no longer", "moved"), "a moved copy logs its stop");
    game_bytes(moving)[9] = 'n';
    check(carry_poll() == 0 && served(moving)[9] != 'n', "a moved copy stays off");
    remove(content, moving);

    const Key resizing = key("aa000003-1111-2222-3333-444444444444", kCarryType);
    g_game[resizing] = {312, pattern(32, 'A')};
    put(content, resizing, game_bytes(resizing), layout);
    game_bytes(resizing).resize(24);  // same allocation, different size
    mark = g_log.size();
    check(carry_poll() == 0 && !carry_tracked(resizing) && logged(mark, "no longer", "size"), "a size change stops and logs");
    remove(content, resizing);

    const Key oversized = key("aa000004-1111-2222-3333-444444444444", kCarryType);
    g_game[oversized] = {313, pattern(32, 'A')};
    g_fake_resource_size = (size_t{64} << 20) + 1;
    mark = g_log.size();
    put(content, oversized, game_bytes(oversized), layout);
    check(!carry_tracked(oversized) && logged(mark, "64 MiB", "aa000004"), "an oversized copy stops and logs at serve, not a later tick");
    g_fake_resource_size = 0;
    remove(content, oversized);

    const Key tail = key("aa000005-1111-2222-3333-444444444444", kCarryType);
    g_game[tail] = {314, pattern(19, 'A')};
    put(content, tail, game_bytes(tail), layout);
    game_bytes(tail)[8] = 'x';
    game_bytes(tail)[18] = 'y';
    check(carry_poll() == 1 && served(tail)[8] == 'x' && served(tail)[18] != 'y', "only complete aligned words carry, never a partial tail memcpy");
    remove(content, tail);

    const Key reverting = key("aa000006-1111-2222-3333-444444444444", kCarryType);
    g_game[reverting] = {315, pattern(32, 'A')};
    put(content, reverting, game_bytes(reverting), layout);
    std::string layer = served(reverting);
    layer[8] = 'K';
    put(quests, reverting, layer, layout);
    remove(quests, reverting);
    game_bytes(reverting)[8] = 'F';
    check(carry_poll() == 1 && served(reverting)[8] == 'F', "removing the claiming layer restores the older copy's claims");
    remove(content, reverting);

    const Key equal_game = key("aa000007-1111-2222-3333-444444444444", kCarryType);
    g_game[equal_game] = {316, pattern(32, 'A')};
    std::string edit = game_bytes(equal_game);
    edit[8] = 'K';
    put(content, equal_game, edit, layout);
    edit[8] = game_bytes(equal_game)[8];
    put(content, equal_game, edit, layout);
    game_bytes(equal_game)[8] = 'F';
    check(carry_poll() == 1 && served(equal_game)[8] == 'F', "re-putting the game's value releases the earlier claim");
    remove(content, equal_game);

    std::printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
