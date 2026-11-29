// SPDX-License-Identifier: MIT
// kiln.settings: save() on a client-hosted (or single-player) world writes the live values into the world's OWN settings,
// the world save slot record of the game's save system (Save2), so they are saved with the world, the game's world menu
// shows them and the world starts with them next time (docs/re/world-settings.md, docs/kiln/services/settings.md).
//
// The record (client 26430625): Save2 + slots + storage * storage_stride + (slot index) * slot_stride, 0x170 bytes: a
// state byte at +0 (2 loaded, 4 = changed: the game's save system writes the slot at its next update and sets 2), the
// world's name (+0x58, {ptr, length}), its gameSettingsPreset (+0xC0) and its 144-byte GameSettings (+0xD8). The game's
// own store (WorldSettingsStore, the target of the difficulty menu's message) copies the block, sets the preset and the
// state 4; kiln.settings calls it with the Custom preset (the only preset with which the game reads the record's values
// when the world starts) on the game's main thread, where the game itself calls it. Without the function (a later build)
// kiln.settings writes the same three fields itself.
//
// The running world: the save system also holds a copy of the slot's info and settings for the world it loaded (filled
// only by the world's load), and the world's own saves (the autosave, a player leaving, the shutdown save) write the slot's
// info and settings from that copy, not from the record; leaving the world then reads every slot back from disk. So the
// values are also put into that copy (settings, preset Custom); 31.31 did not, and every world save undid Save(). The
// save thread reads the copy while it saves the world (its flag +0xB7290 is 1), and the world's saves are committed on the
// server world's thread (on a hosted client the GameServer thread: the server's save 0xE67410 -> 0xDE3300 sets the flag),
// not on the main thread. So the copy is written on the server world's thread, while the flag is 0: no world save can be
// committed between that check and the write. The record stays on the main thread, where the game's own store runs.
//
// Pure (no Windows, no game code): memory goes through Memory, the game's function through StoreFn, so the host tests
// (tests/world_save_test.sh) run it over a fake Save2.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "kiln_api.h"

namespace kset::world {

// sigdb/symbols/client.d/settings.json (feature settings.world_save). -1 = not resolved.
struct Layout {
    int64_t inst_save2 = -1;          // GameServer instance -> the game's save system (Save2)
    int64_t inst_slot = -1;           // instance: u16 world slot id of the world it runs, then a u8 "slot set" (0: an adventure)
    int64_t s2_world_slot = -1;       // Save2: u16 the current world's slot id
    int64_t s2_world_slot_set = -1;   // Save2: u8 1 when a current world is set
    int64_t s2_slots = -1;            // Save2: the first world slot record
    int64_t s2_storage_stride = -1;   // Save2: records of one storage (slot id high byte)
    int64_t slot_count = -1;          // records per storage (slot id low byte = index + 1)
    int64_t storage_count = -1;       // storages
    int64_t slot_stride = -1;         // one record
    int64_t slot_name = -1;           // record: the world's name {char* data, u64 length}
    int64_t slot_preset = -1;         // record: u8 gameSettingsPreset
    int64_t slot_settings = -1;       // record: the world's keen::ecs::GameSettings
    int64_t settings_size = -1;       // bytes of it the record holds (the game's store copies them)
    int64_t slot_dirty = -1;          // record state: changed, to be written by the save system
    int64_t slot_loaded_min = -1;     // record states of a loaded slot: loaded_min .. loaded_max
    int64_t slot_loaded_max = -1;
    int64_t preset_custom = -1;       // the preset with which the world starts with the record's own values
    // the save system's copy of the world it loaded, which the world's own saves write to its slot
    int64_t s2_loaded_slot = -1;      // Save2: u16 the loaded world's slot id
    int64_t s2_loaded_preset = -1;    // Save2: u8 its preset (its saves write the settings only with Custom)
    int64_t s2_loaded_settings = -1;  // Save2: its GameSettings (settings_size bytes)
    int64_t s2_world_job = -1;        // Save2: u32 1 while the save thread loads or saves that world

    bool complete() const;
};

// Guarded memory access (kset::read / kset::write in the service, a buffer in the tests).
struct Memory {
    bool (*read)(uintptr_t address, void* out, size_t size) = nullptr;
    bool (*write)(uintptr_t address, const void* in, size_t size) = nullptr;
};

// Calls the game's store `fn` (save2, settings, preset) under a guard; false when it faulted.
using StoreFn = bool (*)(uintptr_t fn, uintptr_t save2, const void* settings, uint32_t preset);

// One setting's place in the GameSettings block.
struct Span {
    std::string name;
    uint32_t offset = 0, width = 0;
};

// The world a save goes to.
struct Target {
    uintptr_t save2 = 0, record = 0;
    uint16_t slot = 0;
    std::string name;
};

// What Save() on a game client may do before anything is read. KILN_OK: go on; otherwise `why`.
struct Gate {
    bool hosting = false;  // a server world runs in this game (it hosts)
    bool in_world = false; // the game's own client world runs (with hosting false: a joined game)
    bool ready = false;    // kiln.settings found the live block
    bool feature = false;  // sigdb feature settings.world_save (and kiln.settings' own checks of it)
};
KilnResult gate(const Gate& g, const std::string& not_ready, std::string& why);

// The record of a world slot id, 0 when the id names no world slot.
uintptr_t record_of(const Layout& L, uintptr_t save2, uint16_t slot);

// The hosted world's own record: the instance's slot (set: not an adventure) must be the save system's current world,
// and its record loaded. false + why.
bool find(const Layout& L, const Memory& m, uintptr_t instance, Target& out, std::string& why);

// The settings the record holds (inside settings_size) and the names of the others (not saved).
void split(const Layout& L, const std::vector<Span>& all, std::vector<Span>& held, std::vector<std::string>& refused);

// The bytes the record gets: what it holds now, with every held setting's live bytes. Empty when a size is wrong.
std::vector<uint8_t> merge(const Layout& L, const std::vector<uint8_t>& record_now, const std::vector<uint8_t>& live,
                           const std::vector<Span>& held);

// Held settings whose bytes differ between the two images.
std::vector<std::string> changed(const std::vector<uint8_t>& before, const std::vector<uint8_t>& after,
                                 const std::vector<Span>& held);

// Reads the record's settings now (settings_size bytes). false when unreadable.
bool read_settings(const Layout& L, const Memory& m, uintptr_t record, std::vector<uint8_t>& out);

// On the game's main thread: checks that `expect` is still the current world and loaded, stores `image` with the
// Custom preset through the game's store (fn != 0) or by writing the record's settings, preset and state itself, and
// reads them back. `direct` says which way it went. false + msg (nothing stored, or the write did not stick). The record
// only: the running world's copy is store_running's, on another thread.
bool store(const Layout& L, const Memory& m, uintptr_t fn, StoreFn call, const Target& expect,
           const std::vector<uint8_t>& image, bool& direct, std::string& msg);

// On the server world's thread (the thread that commits the world's own saves), after store(): when the save system runs
// this world (its loaded slot is `expect`'s and it is still the current world), writes `image` and the Custom preset into
// the running world's copy and reads them back; true without writing when it runs no copy of this world. false + msg;
// `retry`: nothing written because the save thread is loading or saving the world right now (call again on a later step).
bool store_running(const Layout& L, const Memory& m, const Target& expect, const std::vector<uint8_t>& image,
                   bool& retry, std::string& msg);

// Save()'s result text.
std::string message(const Target& t, size_t saved, size_t changed, const std::vector<std::string>& refused,
                    const std::vector<std::string>& outside);

}  // namespace kset::world
