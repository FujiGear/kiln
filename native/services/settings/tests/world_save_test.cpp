// SPDX-License-Identifier: MIT
// kiln.settings: Save() on a client-hosted world (world_save.h) over a fake of the game's save system (Save2) on the host:
// the slot record's address, the field mapping (the record's 144-byte GameSettings, its Custom preset, the "changed" state
// the save system writes), settings the record does not hold refused, a joined game refused, nothing written when the
// feature is off or the world is not the save system's current one, and the fallback without the game's store. And what
// netjunk saw on 31.31: the running world's own saves (autosave, a player leaving, the shutdown save) write the copy of
// the slot's settings the save system loaded at the world's start, and leaving the world reads every slot back from
// disk, so the saved values must reach that copy too.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../world_save.h"

static int checks = 0, failed = 0;
#define CHECK(c, what)                                                                     \
    do {                                                                                   \
        ++checks;                                                                          \
        if (!(c)) {                                                                        \
            ++failed;                                                                      \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, std::string(what).c_str()); \
        }                                                                                  \
    } while (0)

namespace {

using namespace kset::world;

// ---- a fake address space: one buffer, addresses are offsets + kBase ----
constexpr uintptr_t kBase = 0x10000000;
std::vector<uint8_t> g_mem;
int g_writes = 0;

bool fake_read(uintptr_t a, void* out, size_t n) {
    if (a < kBase || a - kBase + n > g_mem.size()) return false;
    std::memcpy(out, g_mem.data() + (a - kBase), n);
    return true;
}
bool fake_write(uintptr_t a, const void* in, size_t n) {
    if (a < kBase || a - kBase + n > g_mem.size()) return false;
    std::memcpy(g_mem.data() + (a - kBase), in, n);
    ++g_writes;
    return true;
}
const Memory kMem{&fake_read, &fake_write};

template <class T>
void put(uintptr_t a, T v) { std::memcpy(g_mem.data() + (a - kBase), &v, sizeof v); }
template <class T>
T get(uintptr_t a) {
    T v{};
    std::memcpy(&v, g_mem.data() + (a - kBase), sizeof v);
    return v;
}

// Client 26430625: the save system's running copy of the world it loaded (docs/re/world-settings.md section 3): what its
// world saves (0xE1B550, on the save thread) write as the slot's info and settings, filled from the file only when the
// world loads (0xDEAB20).
constexpr uintptr_t kLoadedSlot = 0xb7297;      // u16: the slot id of the loaded world
constexpr uintptr_t kLoadedPreset = 0xb7358;    // u8: its preset (the settings entry is written only with Custom)
constexpr uintptr_t kLoadedSettings = 0xb7370;  // its 144-byte GameSettings
constexpr uintptr_t kWorldJob = 0xb7290;        // u32: 1 while the save thread loads or saves that world

// The world slot's file as far as these tests need it: the info's preset and the settings entry (written only when the
// preset is Custom; without it the world starts with its preset's values).
struct File {
    uint8_t preset = 0;
    bool has_settings = false;
    std::vector<uint8_t> settings;
};
File g_file;

// client 26430625's values (docs/re/world-settings.md)
Layout layout() {
    Layout L;
    L.inst_save2 = 0x1c8;
    L.inst_slot = 0x1754;
    L.s2_world_slot = 0x1192bb;
    L.s2_world_slot_set = 0x1192bd;
    L.s2_slots = 0x990;
    L.s2_storage_stride = 0xe60;
    L.slot_count = 10;
    L.storage_count = 2;
    L.slot_stride = 0x170;
    L.slot_name = 0x58;
    L.slot_preset = 0xc0;
    L.slot_settings = 0xd8;
    L.settings_size = 144;
    L.slot_dirty = 4;
    L.slot_loaded_min = 2;
    L.slot_loaded_max = 6;
    L.preset_custom = 4;
    L.s2_loaded_slot = kLoadedSlot;
    L.s2_loaded_preset = kLoadedPreset;
    L.s2_loaded_settings = kLoadedSettings;
    L.s2_world_job = kWorldJob;
    return L;
}

constexpr uintptr_t kInstance = kBase + 0x100;
constexpr uintptr_t kSave2 = kBase + 0x10000;
constexpr uintptr_t kName = kBase + 0x2000;


// A hosted world in slot `slot` (storage 0, index 2 -> id 0x0003) whose record holds `preset` and a block of 0x11 bytes.
uintptr_t world(const Layout& L, uint16_t slot = 0x0003, uint8_t preset = 0, const char* name = "Embervale") {
    g_mem.assign(0x10000 + 0x119400, 0);
    g_writes = 0;
    put<uintptr_t>(kInstance + L.inst_save2, kSave2);
    put<uint16_t>(kInstance + L.inst_slot, slot);
    put<uint8_t>(kInstance + L.inst_slot + 2, 1);
    put<uint16_t>(kSave2 + L.s2_world_slot, slot);
    put<uint8_t>(kSave2 + L.s2_world_slot_set, 1);
    const uintptr_t rec = kSave2 + L.s2_slots + (slot >> 8) * L.s2_storage_stride + ((slot & 0xff) - 1) * L.slot_stride;
    put<uint8_t>(rec, 2);  // loaded, clean
    std::memcpy(g_mem.data() + (kName - kBase), name, std::strlen(name));
    put<uintptr_t>(rec + L.slot_name, kName);
    put<uint64_t>(rec + L.slot_name + 8, std::strlen(name));
    put<uint8_t>(rec + L.slot_preset, preset);
    std::memset(g_mem.data() + (rec + L.slot_settings - kBase), 0x11, 144);
    // the world was loaded from its file: the save system's running copy holds the same values
    put<uint16_t>(kSave2 + kLoadedSlot, slot);
    put<uint8_t>(kSave2 + kLoadedPreset, preset);
    std::memset(g_mem.data() + (kSave2 + kLoadedSettings - kBase), 0x11, 144);
    put<uint32_t>(kSave2 + kWorldJob, 0);
    g_file = File{preset, preset == 4, std::vector<uint8_t>(144, 0x11)};
    return rec;
}

// The game's save system over the fake, as client 26430625 has it (docs/re/world-settings.md section 3).
// The slot pump (0xE2F410 -> 0xE28260 -> the save thread's 0xDFB950 / 0xE38470): a record marked changed is written to
// its file (the info's preset; the settings entry when Custom) and is clean again.
void game_pump(const Layout& L, uintptr_t rec) {
    if (get<uint8_t>(rec) != 4) return;
    put<uint8_t>(rec, 2);
    g_file.preset = get<uint8_t>(rec + L.slot_preset);
    g_file.has_settings = g_file.preset == 4;
    if (g_file.has_settings) std::memcpy(g_file.settings.data(), g_mem.data() + (rec + L.slot_settings - kBase), 144);
}
// One of the running world's own saves (0xE1B550: the 30-second autosave, a player leaving, the shutdown save): the
// info and the settings entry from the save system's running copy, not from the record.
void game_world_save() {
    g_file.preset = get<uint8_t>(kSave2 + kLoadedPreset);
    g_file.has_settings = g_file.preset == 4;
    if (g_file.has_settings) std::memcpy(g_file.settings.data(), g_mem.data() + (kSave2 + kLoadedSettings - kBase), 144);
    else g_file.settings.assign(144, 0);  // the file is written whole: no settings entry
}
// Leaving the world (0xDDF650 from the play state's exit): the save system reads every slot back from disk (0xDDF360),
// which is what the main menu then shows and what the next start uses.
void game_leave_and_reload(const Layout& L, uintptr_t rec) {
    put<uint16_t>(kSave2 + kLoadedSlot, 0);
    put<uint8_t>(rec + L.slot_preset, g_file.preset);
    std::memcpy(g_mem.data() + (rec + L.slot_settings - kBase), g_file.settings.data(), 144);
    put<uint8_t>(rec, 2);
}

// The game's store as the game has it (WorldSettingsStore at client 0xE23AC0): the current world's record gets the block,
// the preset and the state "changed".
int g_calls = 0;
uint32_t g_call_preset = 0;
bool fake_store(uintptr_t fn, uintptr_t save2, const void* settings, uint32_t preset) {
    ++g_calls;
    g_call_preset = preset;
    if (fn != 0xE23AC0) return false;
    const Layout L = layout();
    const uint16_t slot = get<uint16_t>(save2 + L.s2_world_slot);
    const uintptr_t rec = save2 + L.s2_slots + (slot >> 8) * L.s2_storage_stride + ((slot & 0xff) - 1) * L.slot_stride;
    fake_write(rec + L.slot_settings, settings, 144);
    const uint8_t p = static_cast<uint8_t>(preset), dirty = 4;
    fake_write(rec + L.slot_preset, &p, 1);
    fake_write(rec, &dirty, 1);
    return true;
}
bool faulting_store(uintptr_t, uintptr_t, const void*, uint32_t) { ++g_calls; return false; }
// A store that "succeeds" but writes nothing (the game's save system not ready: the function returns at once).
bool silent_store(uintptr_t, uintptr_t, const void*, uint32_t) { ++g_calls; return true; }

std::vector<Span> catalog() {
    // a few real fields of keen::ecs::GameSettings (docs/re/settings.md)
    return {{"playerHealthFactor", 0x00, 4}, {"enableDurability", 0x14, 1}, {"fromHungerToStarving", 0x20, 8},
            {"weatherFrequency", 0x2E, 1},  {"dayTimeDuration", 0x78, 8},  {"nightTimeDuration", 0x80, 8},
            {"flameLevelFogRemoval", 0x89, 1}};
}

void test_layout_complete() {
    Layout L = layout();
    CHECK(L.complete(), "every value set: complete");
    L.slot_dirty = -1;
    CHECK(!L.complete(), "a missing constant: incomplete");
    L = layout();
    L.s2_loaded_settings = -1;
    CHECK(!L.complete(), "the running world's copy unknown: incomplete (its saves would undo Save())");
    L = layout();
    L.s2_world_job = -1;
    CHECK(!L.complete(), "the save thread's world job flag unknown: incomplete");
    L = layout();
    L.settings_size = 0;
    CHECK(!L.complete(), "settings size 0: incomplete");
}

void test_record_of() {
    const Layout L = layout();
    CHECK(record_of(L, kSave2, 0x0001) == kSave2 + 0x990, "slot 0x0001: the first record");
    CHECK(record_of(L, kSave2, 0x0003) == kSave2 + 0x990 + 2 * 0x170, "slot 0x0003: index 2");
    CHECK(record_of(L, kSave2, 0x010A) == kSave2 + 0x990 + 0xe60 + 9 * 0x170, "slot 0x010A: storage 1, index 9");
    CHECK(record_of(L, kSave2, 0x0000) == 0, "low byte 0: no slot");
    CHECK(record_of(L, kSave2, 0x000B) == 0, "index 10 of 10: no slot");
    CHECK(record_of(L, kSave2, 0x0201) == 0, "storage 2 of 2: no slot");
    CHECK(record_of(L, 0, 0x0001) == 0, "no save system: no slot");
    Layout bad = L;
    bad.slot_stride = -1;
    CHECK(record_of(bad, kSave2, 0x0001) == 0, "incomplete layout: no slot");
}

void test_find() {
    const Layout L = layout();
    const uintptr_t rec = world(L);
    Target t;
    std::string why;
    CHECK(find(L, kMem, kInstance, t, why), "a hosted world in slot 3 is found: " + why);
    CHECK(t.save2 == kSave2 && t.record == rec && t.slot == 0x0003, "target: save system, record, slot");
    CHECK(t.name == "Embervale", "the world's name from the record: " + t.name);

    world(L);
    put<uint8_t>(kInstance + L.inst_slot + 2, 0);
    CHECK(!find(L, kMem, kInstance, t, why) && why.find("adventure") != std::string::npos, "no slot (an adventure): " + why);

    world(L);
    put<uint16_t>(kSave2 + L.s2_world_slot, 0x0004);
    CHECK(!find(L, kMem, kInstance, t, why) && why.find("current") != std::string::npos,
          "the save system's current world is another slot: " + why);

    world(L);
    put<uint8_t>(kSave2 + L.s2_world_slot_set, 0);
    CHECK(!find(L, kMem, kInstance, t, why), "no current world in the save system: " + why);

    const uintptr_t r2 = world(L);
    put<uint8_t>(r2, 0);
    CHECK(!find(L, kMem, kInstance, t, why) && why.find("not loaded") != std::string::npos, "record empty (state 0): " + why);
    put<uint8_t>(r2, 7);
    CHECK(!find(L, kMem, kInstance, t, why), "record state past loaded_max: " + why);

    world(L);
    put<uintptr_t>(kInstance + L.inst_save2, 0);
    CHECK(!find(L, kMem, kInstance, t, why) && why.find("save system") != std::string::npos, "no save system: " + why);

    world(L, 0x0003, 0, "");
    CHECK(find(L, kMem, kInstance, t, why) && t.name.empty(), "an unnamed world is still found");

    Layout bad = layout();
    bad.slot_name = -1;
    world(L);
    CHECK(!find(bad, kMem, kInstance, t, why) && why.find("settings.world_save") != std::string::npos,
          "incomplete layout: refused naming the feature: " + why);
}

void test_split() {
    Layout L = layout();
    std::vector<Span> held;
    std::vector<std::string> refused;
    split(L, catalog(), held, refused);
    CHECK(held.size() == catalog().size() && refused.empty(), "every field inside 144 bytes is held");

    auto all = catalog();
    all.push_back({"futureSetting", 0x90, 4});  // past the record's 144 bytes
    all.push_back({"straddles", 0x8E, 4});      // crosses its end
    split(L, all, held, refused);
    CHECK(held.size() == catalog().size(), "the two outside are not held");
    CHECK(refused.size() == 2 && refused[0] == "futureSetting" && refused[1] == "straddles", "and are refused by name");
}

void test_merge_and_changed() {
    const Layout L = layout();
    std::vector<uint8_t> rec(144, 0x11), live(144, 0x22);
    std::vector<Span> held = {{"playerHealthFactor", 0x00, 4}, {"dayTimeDuration", 0x78, 8}};
    const auto img = merge(L, rec, live, held);
    CHECK(img.size() == 144, "image is the record's size");
    if (img.size() == 144) {
        CHECK(img[0] == 0x22 && img[3] == 0x22 && img[0x78] == 0x22 && img[0x7f] == 0x22, "held fields carry the live bytes");
        CHECK(img[4] == 0x11 && img[0x80] == 0x11, "the rest keeps the record's bytes");
    }
    const auto ch = changed(rec, img, held);
    CHECK(ch.size() == 2, "both held fields changed");
    std::vector<uint8_t> same = rec;
    CHECK(changed(rec, same, held).empty(), "nothing changed");
    CHECK(merge(L, std::vector<uint8_t>(10), live, held).empty(), "wrong record size: no image");
    CHECK(merge(L, rec, std::vector<uint8_t>(100), held).empty(), "live block smaller than the record: no image");
    std::vector<uint8_t> big(160, 0x33);
    CHECK(merge(L, rec, big, held).size() == 144, "a larger live block: the record's 144 bytes");
}

void test_store_through_the_game() {
    const Layout L = layout();
    const uintptr_t rec = world(L, 0x0003, 1);  // Relaxed
    Target t;
    std::string why;
    CHECK(find(L, kMem, kInstance, t, why), "found");
    std::vector<uint8_t> img(144, 0x5A);
    bool direct = true, retry = true;
    std::string msg;
    g_calls = 0;
    CHECK(store(L, kMem, 0xE23AC0, &fake_store, t, img, direct, msg), "stored: " + msg);
    CHECK(g_calls == 1 && g_call_preset == 4, "the game's store was called once with the Custom preset");
    CHECK(!direct, "through the game's store");
    CHECK(std::memcmp(g_mem.data() + (rec + 0xd8 - kBase), img.data(), 144) == 0, "the record holds the image");
    CHECK(get<uint8_t>(rec + 0xc0) == 4, "the record's preset is Custom");
    CHECK(get<uint8_t>(rec) == 4, "the record is marked changed (the save system writes it)");
    // then, on the server world's thread, the running world's copy
    CHECK(store_running(L, kMem, t, img, retry, msg), "the running world's copy stored: " + msg);
    CHECK(!retry, "not asked to wait");
    CHECK(std::memcmp(g_mem.data() + (kSave2 + kLoadedSettings - kBase), img.data(), 144) == 0,
          "the running world's copy holds the image");
    CHECK(get<uint8_t>(kSave2 + kLoadedPreset) == 4, "the running world's copy has the Custom preset");
    CHECK(msg.find("running world's copy holds them") != std::string::npos, "the message says so: " + msg);
}

void test_store_direct_fallback() {
    const Layout L = layout();
    const uintptr_t rec = world(L);
    Target t;
    std::string why;
    find(L, kMem, kInstance, t, why);
    std::vector<uint8_t> img(144, 0x6B);
    bool direct = false, retry = true;
    std::string msg;
    g_calls = 0;
    CHECK(store(L, kMem, 0, &fake_store, t, img, direct, msg), "stored without the game's store: " + msg);
    CHECK(g_calls == 0 && direct, "the fields were written directly");
    CHECK(std::memcmp(g_mem.data() + (rec + 0xd8 - kBase), img.data(), 144) == 0, "record settings");
    CHECK(get<uint8_t>(rec + 0xc0) == 4 && get<uint8_t>(rec) == 4, "preset Custom, state changed");
    CHECK(store_running(L, kMem, t, img, retry, msg) && !retry, "the running world's copy: " + msg);
    CHECK(std::memcmp(g_mem.data() + (kSave2 + kLoadedSettings - kBase), img.data(), 144) == 0 &&
              get<uint8_t>(kSave2 + kLoadedPreset) == 4,
          "the running world's copy too");
}

// The save thread reads the running copy while it saves the world (the game's save request refuses while its flag is
// 1): nothing is written then, and the caller tries again on a later step.
void test_store_waits_for_the_games_world_save() {
    const Layout L = layout();
    world(L);
    Target t;
    std::string why, msg;
    find(L, kMem, kInstance, t, why);
    std::vector<uint8_t> img(144, 0x4D);
    bool retry = false;
    put<uint32_t>(kSave2 + kWorldJob, 1);
    const auto before = g_mem;
    g_writes = 0;
    CHECK(!store_running(L, kMem, t, img, retry, msg) && retry, "the world is being saved: not now, try again: " + msg);
    CHECK(g_writes == 0 && g_mem == before, "the world is being saved: nothing written");
    put<uint32_t>(kSave2 + kWorldJob, 0);
    CHECK(store_running(L, kMem, t, img, retry, msg) && !retry, "the next step: stored: " + msg);
    CHECK(get<uint8_t>(kSave2 + kLoadedSettings) == 0x4D && get<uint8_t>(kSave2 + kLoadedPreset) == 4, "the running copy");
}

// The world's own saves are committed on the GameServer thread, not on the main thread: on client 26430625 the server's
// save state machine 0xE67410 (thread "GameServer" 0xE52690 -> 0xE61110 -> 0xE5FA70 -> 0xE66750) requests the save
// (0xE24720) and commits it in 0xDE3300, which sets +0xB7290 to 1 and wakes the save thread, whose WorldSave then reads
// the running copy. A check of the flag on the main thread cannot hold such a save off: it may be committed right after
// the check, while the main thread writes. Modelled here: the GameServer thread commits a world save while the main
// thread is in the game's store. The main thread must then not write the copy at all.
int g_copy_writes_while_saving = 0;
bool racing_write(uintptr_t a, const void* in, size_t n) {
    const uintptr_t lo = kSave2 + kLoadedPreset, hi = kSave2 + kLoadedSettings + 144;  // the copy's preset .. settings
    if (a < hi && a + n > lo && (get<uint32_t>(kSave2 + kWorldJob) & 0xFF) == 1) ++g_copy_writes_while_saving;
    return fake_write(a, in, n);
}
bool committing_store(uintptr_t fn, uintptr_t save2, const void* settings, uint32_t preset) {
    put<uint32_t>(kSave2 + kWorldJob, 1);  // 0xDE3300 on the GameServer thread, at this moment
    return fake_store(fn, save2, settings, preset);
}

void test_main_thread_store_leaves_the_running_copy_alone() {
    const Layout L = layout();
    const uintptr_t rec = world(L);
    Target t;
    std::string why, msg;
    find(L, kMem, kInstance, t, why);
    std::vector<uint8_t> img(144, 0x2C);
    bool direct = false, retry = false;
    const Memory racing{&fake_read, &racing_write};
    g_copy_writes_while_saving = 0;
    store(L, racing, 0xE23AC0, &committing_store, t, img, direct, msg);
    CHECK(g_copy_writes_while_saving == 0,
          "no write to the running world's copy while the save thread saves the world (" +
              std::to_string(g_copy_writes_while_saving) + " writes)");
    CHECK(get<uint8_t>(kSave2 + kLoadedSettings) == 0x11 && get<uint8_t>(kSave2 + kLoadedPreset) == 0,
          "the main thread's store leaves the running world's copy to the GameServer thread");
    CHECK(std::memcmp(g_mem.data() + (rec + 0xd8 - kBase), img.data(), 144) == 0 && get<uint8_t>(rec) == 4,
          "the record is stored (it is the main thread's)");
    // on the GameServer thread, which committed that save: it waits until the save thread is done, then writes
    CHECK(!store_running(L, racing, t, img, retry, msg) && retry, "the GameServer thread waits for the save: " + msg);
    put<uint32_t>(kSave2 + kWorldJob, 0);  // the save thread finished (0xE1752E)
    CHECK(store_running(L, racing, t, img, retry, msg), "then writes the copy: " + msg);
    CHECK(g_copy_writes_while_saving == 0 && get<uint8_t>(kSave2 + kLoadedSettings) == 0x2C,
          "the copy written, never while the world was being saved");
}

// The save system runs no copy of this world (none loaded, or another slot): the record alone, the copy untouched.
void test_store_without_a_running_copy() {
    const Layout L = layout();
    for (uint16_t other : {uint16_t{0}, uint16_t{0x0005}}) {
        const uintptr_t rec = world(L);
        Target t;
        std::string why, msg;
        find(L, kMem, kInstance, t, why);
        put<uint16_t>(kSave2 + kLoadedSlot, other);
        std::vector<uint8_t> img(144, 0x3E);
        bool direct = false, retry = true;
        CHECK(store(L, kMem, 0xE23AC0, &fake_store, t, img, direct, msg), "stored: " + msg);
        CHECK(get<uint8_t>(rec) == 4 && get<uint8_t>(rec + 0xd8) == 0x3E, "the record holds them");
        CHECK(store_running(L, kMem, t, img, retry, msg) && !retry, "nothing to update, done: " + msg);
        CHECK(get<uint8_t>(kSave2 + kLoadedSettings) == 0x11 && get<uint8_t>(kSave2 + kLoadedPreset) == 0,
              "the copy of another world is untouched");
        CHECK(msg.find("no copy of this world") != std::string::npos, "said: " + msg);
    }
}

// The world's load is still running on the save thread (a Save() right at the world's start): the load reset the copy
// and its slot id (0xDEAB20 -> 0xE15F00) and fills them from the file at its end, so the copy must wait for the flag,
// not take the slot id 0 for "no copy of this world".
void test_store_running_waits_for_the_worlds_load() {
    const Layout L = layout();
    world(L);
    Target t;
    std::string why, msg;
    find(L, kMem, kInstance, t, why);
    put<uint16_t>(kSave2 + kLoadedSlot, 0);
    put<uint32_t>(kSave2 + kWorldJob, 1);
    std::vector<uint8_t> img(144, 0x6E);
    bool retry = false;
    CHECK(!store_running(L, kMem, t, img, retry, msg) && retry, "the world is being loaded: try again: " + msg);
    put<uint16_t>(kSave2 + kLoadedSlot, t.slot);  // the load is done (0xDEADAD)
    put<uint32_t>(kSave2 + kWorldJob, 0);
    CHECK(store_running(L, kMem, t, img, retry, msg) && !retry && get<uint8_t>(kSave2 + kLoadedSettings) == 0x6E &&
              get<uint8_t>(kSave2 + kLoadedPreset) == 4,
          "then the copy the load filled gets them: " + msg);
}

// The running copy's own refusals: nothing written when the layout is incomplete, the image does not fit or the world
// is no longer the current one (another world started while the job waited).
void test_store_running_refusals_write_nothing() {
    const Layout L = layout();
    std::vector<uint8_t> img(144, 0x7C);
    bool retry = true;
    std::string msg, why;
    Target t;
    world(L);
    find(L, kMem, kInstance, t, why);
    Layout off = layout();
    off.s2_loaded_settings = -1;
    auto before = g_mem;
    g_writes = 0;
    CHECK(!store_running(off, kMem, t, img, retry, msg) && !retry, "incomplete layout: refused: " + msg);
    CHECK(!store_running(L, kMem, t, std::vector<uint8_t>(100), retry, msg) && !retry, "image of 100 bytes: refused");
    put<uint16_t>(kSave2 + L.s2_world_slot, 0x0001);
    before = g_mem;
    CHECK(!store_running(L, kMem, t, img, retry, msg) && !retry && msg.find("current") != std::string::npos,
          "another current world: refused: " + msg);
    CHECK(g_writes == 0 && g_mem == before, "refused: nothing written");
}

void test_store_refusals_write_nothing() {
    const Layout L = layout();
    std::vector<uint8_t> img(144, 0x7C);
    bool direct = false;
    std::string msg, why;
    Target t;

    // the feature is off (a constant missing): nothing read for writing, nothing written
    world(L);
    find(L, kMem, kInstance, t, why);
    Layout off = layout();
    off.slot_settings = -1;
    auto before = g_mem;
    g_writes = g_calls = 0;
    CHECK(!store(off, kMem, 0xE23AC0, &fake_store, t, img, direct, msg), "incomplete layout: refused");
    CHECK(g_writes == 0 && g_calls == 0 && g_mem == before, "feature off: nothing written, the game not called");

    // the world changed between Save() and the main thread (another current slot)
    world(L);
    find(L, kMem, kInstance, t, why);
    put<uint16_t>(kSave2 + L.s2_world_slot, 0x0001);
    before = g_mem;
    g_writes = g_calls = 0;
    CHECK(!store(L, kMem, 0xE23AC0, &fake_store, t, img, direct, msg) && msg.find("current") != std::string::npos,
          "another current world: refused: " + msg);
    CHECK(g_writes == 0 && g_calls == 0 && g_mem == before, "another current world: nothing written");

    // the record was unloaded
    const uintptr_t rec = world(L);
    find(L, kMem, kInstance, t, why);
    put<uint8_t>(rec, 0);
    g_writes = g_calls = 0;
    CHECK(!store(L, kMem, 0xE23AC0, &fake_store, t, img, direct, msg), "record unloaded: refused: " + msg);
    CHECK(g_writes == 0 && g_calls == 0, "record unloaded: nothing written");

    // wrong image size
    world(L);
    find(L, kMem, kInstance, t, why);
    g_writes = g_calls = 0;
    CHECK(!store(L, kMem, 0xE23AC0, &fake_store, t, std::vector<uint8_t>(100), direct, msg), "image of 100 bytes: refused");
    CHECK(g_writes == 0 && g_calls == 0, "wrong image: nothing written");

    // the game's store faults
    world(L);
    find(L, kMem, kInstance, t, why);
    CHECK(!store(L, kMem, 0xE23AC0, &faulting_store, t, img, direct, msg) && msg.find("fault") != std::string::npos,
          "the game's store faulted: reported: " + msg);

    // the game's store returns without storing (its save system not ready): the read-back says so
    const uintptr_t r3 = world(L);
    find(L, kMem, kInstance, t, why);
    CHECK(!store(L, kMem, 0xE23AC0, &silent_store, t, img, direct, msg) && msg.find("did not take") != std::string::npos,
          "the game's store took nothing: reported: " + msg);
    CHECK(get<uint8_t>(r3) == 2 && get<uint8_t>(r3 + 0xd8) == 0x11, "and the record is as it was");
    CHECK(get<uint8_t>(kSave2 + kLoadedSettings) == 0x11 && get<uint8_t>(kSave2 + kLoadedPreset) == 0,
          "and the running world's copy too (the main thread's store never writes it)");
}

// netjunk's report (31.31): Save() said the record holds them and is marked for writing, the world closed, and the
// main menu and every later start had the old values. The slot pump did write them, then the world's own saves wrote
// the copy loaded at the start back over them, and leaving the world read the file back into the record.
void test_saved_values_survive_the_worlds_own_saves() {
    for (uint8_t preset : {uint8_t{4}, uint8_t{0}}) {  // a world already on Custom (his), and one on Default
        const std::string tag = preset == 4 ? "a Custom world: " : "a Default world: ";
        const Layout L = layout();
        const uintptr_t rec = world(L, 0x0103, preset, "A New Beginning");
        Target t;
        std::string why, msg;
        CHECK(find(L, kMem, kInstance, t, why), tag + "found: " + why);
        std::vector<uint8_t> img(144, 0x5A);
        bool direct = true, retry = true;
        CHECK(store(L, kMem, 0xE23AC0, &fake_store, t, img, direct, msg), tag + "stored: " + msg);
        game_world_save();     // the autosave, before the next server step: the old copy, as on 31.31
        CHECK(store_running(L, kMem, t, img, retry, msg) && !retry, tag + "the next server step: the running copy: " + msg);
        game_pump(L, rec);     // the next frame: the slot is written
        game_world_save();     // the player leaves
        game_world_save();     // the shutdown save
        game_leave_and_reload(L, rec);
        CHECK(g_file.preset == 4 && g_file.has_settings, tag + "the file's last write has the Custom preset and the settings");
        CHECK(g_file.settings == img, tag + "the file's settings are the saved ones, not the world's start values");
        CHECK(get<uint8_t>(rec + L.slot_preset) == 4, tag + "after leaving, the record (the main menu) is Custom");
        CHECK(std::memcmp(g_mem.data() + (rec + L.slot_settings - kBase), img.data(), 144) == 0,
              tag + "after leaving, the record (the main menu, the next start) holds the saved values");
    }
}

void test_gate() {
    std::string why;
    // {hosting, in_world, ready, feature}
    CHECK(gate({true, true, true, true}, "nr", why) == KILN_OK, "hosting, ready, feature on: go");
    CHECK(gate({true, false, true, true}, "nr", why) == KILN_OK, "hosting before the host's own client world: go");
    CHECK(gate({false, true, false, true}, "nr", why) == KILN_ERR_UNAVAILABLE && why.find("joined") != std::string::npos,
          "a joined game: refused: " + why);
    CHECK(gate({false, true, true, true}, "nr", why) == KILN_ERR_UNAVAILABLE && why.find("joined") != std::string::npos,
          "no server world here even if a block was seen: refused as joined: " + why);
    CHECK(gate({false, false, false, true}, "nr", why) == KILN_ERR_UNAVAILABLE && why.find("no world") != std::string::npos,
          "the main menu: refused, no world: " + why);
    CHECK(gate({true, true, false, true}, "not found yet", why) == KILN_ERR_UNAVAILABLE && why == "not found yet",
          "hosting, not ready: the readiness text: " + why);
    CHECK(gate({true, true, true, false}, "nr", why) == KILN_ERR_UNAVAILABLE &&
              why.find("settings.world_save") != std::string::npos,
          "feature off: refused naming the feature: " + why);
}

void test_message() {
    Target t;
    t.name = "Embervale";
    t.slot = 0x0003;
    std::string m = message(t, 38, 2, {}, {});
    CHECK(m.find("saved 38 settings (2 changed) to the world 'Embervale'") == 0, m);
    CHECK(m.find("Custom") != std::string::npos, "names the preset: " + m);
    CHECK(m.find("refused") == std::string::npos && m.find("clamp") == std::string::npos, "nothing refused: " + m);
    m = message(t, 37, 0, {"futureSetting"}, {"dayTimeDuration"});
    CHECK(m.find("not saved") != std::string::npos && m.find("futureSetting") != std::string::npos, "refused named: " + m);
    CHECK(m.find("dayTimeDuration") != std::string::npos && m.find("clamp") != std::string::npos, "outside named: " + m);
    t.name.clear();
    m = message(t, 38, 0, {}, {});
    CHECK(m.find("save slot 3") != std::string::npos, "an unnamed world by its slot: " + m);
}

}  // namespace

int main() {
    test_layout_complete();
    test_record_of();
    test_find();
    test_split();
    test_merge_and_changed();
    test_store_through_the_game();
    test_store_direct_fallback();
    test_store_refusals_write_nothing();
    test_store_waits_for_the_games_world_save();
    test_main_thread_store_leaves_the_running_copy_alone();
    test_store_without_a_running_copy();
    test_store_running_waits_for_the_worlds_load();
    test_store_running_refusals_write_nothing();
    test_saved_values_survive_the_worlds_own_saves();
    test_gate();
    test_message();
    std::printf("SUMMARY settings-world-save-test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
