// SPDX-License-Identifier: MIT
#include "world_save.h"

#include <cstring>

namespace kset::world {

namespace {

template <class T>
bool rd(const Memory& m, uintptr_t a, T& out) {
    return a && m.read && m.read(a, &out, sizeof out);
}

std::string hex16(uint16_t v) {
    static const char* d = "0123456789ABCDEF";
    std::string s = "0x";
    for (int i = 12; i >= 0; i -= 4) s += d[(v >> i) & 0xF];
    return s;
}

// The slot number the game's world list shows (1-based within its storage).
std::string slot_words(uint16_t slot) {
    std::string s = "save slot " + std::to_string(slot & 0xFF);
    if (slot >> 8) s += " of storage " + std::to_string(slot >> 8);
    return s;
}

bool loaded(const Layout& L, uint8_t state) {
    return state >= L.slot_loaded_min && state <= L.slot_loaded_max;
}

std::string list(const std::vector<std::string>& v) {
    std::string s;
    for (const std::string& x : v) s += (s.empty() ? "" : ", ") + x;
    return s;
}

}  // namespace

bool Layout::complete() const {
    const int64_t all[] = {inst_save2,   inst_slot,     s2_world_slot, s2_world_slot_set, s2_slots,
                           s2_storage_stride, slot_count, storage_count, slot_stride,   slot_name,
                           slot_preset,  slot_settings, settings_size, slot_dirty,        slot_loaded_min,
                           slot_loaded_max, preset_custom, s2_loaded_slot, s2_loaded_preset, s2_loaded_settings,
                           s2_world_job};
    for (int64_t v : all)
        if (v < 0) return false;
    return settings_size > 0 && slot_stride > 0 && slot_count > 0 && storage_count > 0 &&
           slot_settings + settings_size <= slot_stride && slot_preset < slot_stride && slot_name + 16 <= slot_stride &&
           slot_dirty <= 0xFF && preset_custom <= 0xFF && slot_loaded_min <= slot_loaded_max;
}

KilnResult gate(const Gate& g, const std::string& not_ready, std::string& why) {
    why.clear();
    if (!g.hosting) {
        why = g.in_world ? "joined game: the world runs on its host, whose game keeps its settings; Save() writes a "
                           "world's own settings only in a world this game hosts (single player or hosted co-op)"
                         : "no world runs in this game (main menu or loading); Save() writes the settings of a world "
                           "this game hosts while it runs";
        return KILN_ERR_UNAVAILABLE;
    }
    if (!g.ready) {
        why = not_ready;
        return KILN_ERR_UNAVAILABLE;
    }
    if (!g.feature) {
        why = "client-hosted world: the world's own settings are not reachable on this game build (sigdb feature "
              "settings.world_save is off); live changes still apply to the running world";
        return KILN_ERR_UNAVAILABLE;
    }
    return KILN_OK;
}

uintptr_t record_of(const Layout& L, uintptr_t save2, uint16_t slot) {
    if (!save2 || !L.complete()) return 0;
    const unsigned low = slot & 0xFF, storage = slot >> 8;
    if (low == 0 || low > static_cast<unsigned>(L.slot_count) || storage >= static_cast<unsigned>(L.storage_count))
        return 0;
    return save2 + static_cast<uintptr_t>(L.s2_slots) + storage * static_cast<uintptr_t>(L.s2_storage_stride) +
           (low - 1) * static_cast<uintptr_t>(L.slot_stride);
}

bool find(const Layout& L, const Memory& m, uintptr_t instance, Target& out, std::string& why) {
    out = Target{};
    if (!L.complete()) return why = "the world's save slot layout is not known on this build (settings.world_save)", false;
    uintptr_t save2 = 0;
    uint16_t slot = 0;
    uint8_t slot_set = 0;
    if (!rd(m, instance + L.inst_save2, save2) || !save2)
        return why = "the hosted world has no save system (nothing to save the world's settings with)", false;
    if (!rd(m, instance + L.inst_slot, slot) || !rd(m, instance + L.inst_slot + 2, slot_set))
        return why = "the hosted world's save slot is unreadable", false;
    if (!slot_set) return why = "this world has no save slot of its own (an adventure)", false;
    uint16_t current = 0;
    uint8_t current_set = 0;
    if (!rd(m, save2 + L.s2_world_slot, current) || !rd(m, save2 + L.s2_world_slot_set, current_set))
        return why = "the save system's current world is unreadable", false;
    if (!current_set || current != slot)
        return why = "the hosted world (" + slot_words(slot) + ") is not the save system's current world (" +
                     (current_set ? slot_words(current) : std::string("none")) + "); nothing written",
               false;
    const uintptr_t rec = record_of(L, save2, slot);
    if (!rec) return why = "slot " + hex16(slot) + " is not a world save slot of this build", false;
    uint8_t state = 0;
    if (!rd(m, rec, state)) return why = "the world's save slot record is unreadable", false;
    if (!loaded(L, state))
        return why = "the world's save slot (" + slot_words(slot) + ") is not loaded (state " + std::to_string(state) + ")",
               false;
    out.save2 = save2;
    out.record = rec;
    out.slot = slot;
    uintptr_t name_ptr = 0;
    uint64_t name_len = 0;
    if (rd(m, rec + L.slot_name, name_ptr) && rd(m, rec + L.slot_name + 8, name_len) && name_ptr && name_len > 0 &&
        name_len <= 256) {
        char buf[257] = {};
        if (m.read(name_ptr, buf, static_cast<size_t>(name_len))) out.name.assign(buf, static_cast<size_t>(name_len));
    }
    return true;
}

void split(const Layout& L, const std::vector<Span>& all, std::vector<Span>& held, std::vector<std::string>& refused) {
    held.clear();
    refused.clear();
    for (const Span& s : all) {
        if (L.settings_size > 0 && s.width > 0 && static_cast<int64_t>(s.offset) + s.width <= L.settings_size)
            held.push_back(s);
        else
            refused.push_back(s.name);
    }
}

std::vector<uint8_t> merge(const Layout& L, const std::vector<uint8_t>& record_now, const std::vector<uint8_t>& live,
                           const std::vector<Span>& held) {
    const size_t n = L.settings_size > 0 ? static_cast<size_t>(L.settings_size) : 0;
    if (!n || record_now.size() != n || live.size() < n) return {};
    std::vector<uint8_t> out = record_now;
    for (const Span& s : held)
        if (s.offset + s.width <= n) std::memcpy(out.data() + s.offset, live.data() + s.offset, s.width);
    return out;
}

std::vector<std::string> changed(const std::vector<uint8_t>& before, const std::vector<uint8_t>& after,
                                 const std::vector<Span>& held) {
    std::vector<std::string> out;
    for (const Span& s : held)
        if (s.offset + s.width <= before.size() && s.offset + s.width <= after.size() &&
            std::memcmp(before.data() + s.offset, after.data() + s.offset, s.width) != 0)
            out.push_back(s.name);
    return out;
}

bool read_settings(const Layout& L, const Memory& m, uintptr_t record, std::vector<uint8_t>& out) {
    out.clear();
    if (!L.complete() || !record || !m.read) return false;
    out.resize(static_cast<size_t>(L.settings_size));
    if (!m.read(record + L.slot_settings, out.data(), out.size())) return out.clear(), false;
    return true;
}

bool store(const Layout& L, const Memory& m, uintptr_t fn, StoreFn call, const Target& expect,
           const std::vector<uint8_t>& image, bool& direct, std::string& msg) {
    direct = false;
    msg.clear();
    if (!L.complete() || !m.read || !m.write)
        return msg = "the world's save slot layout is not known on this build (settings.world_save); nothing written", false;
    if (image.size() != static_cast<size_t>(L.settings_size))
        return msg = "the settings image is " + std::to_string(image.size()) + " bytes, the world's record holds " +
                     std::to_string(L.settings_size) + "; nothing written",
               false;
    // The world may have changed since Save() looked (it runs a frame earlier, on the world's thread).
    uint16_t current = 0;
    uint8_t current_set = 0, state = 0;
    if (!rd(m, expect.save2 + L.s2_world_slot, current) || !rd(m, expect.save2 + L.s2_world_slot_set, current_set) ||
        !current_set || current != expect.slot || record_of(L, expect.save2, current) != expect.record)
        return msg = "the world (" + slot_words(expect.slot) + ") is no longer the save system's current world; nothing written",
               false;
    if (!rd(m, expect.record, state) || !loaded(L, state))
        return msg = "the world's save slot record is no longer loaded; nothing written", false;
    const uint8_t custom = static_cast<uint8_t>(L.preset_custom), dirty = static_cast<uint8_t>(L.slot_dirty);
    if (fn && call) {
        if (!call(fn, expect.save2, image.data(), custom))
            return msg = "the game's world settings store faulted; the record may be unchanged", false;
    } else {
        direct = true;
        if (!m.write(expect.record + L.slot_settings, image.data(), image.size()) ||
            !m.write(expect.record + L.slot_preset, &custom, 1) || !m.write(expect.record, &dirty, 1))
            return msg = "writing the world's save slot record faulted", false;
    }
    // Read back what the save system will write: the block, the Custom preset, and the record marked changed (the save
    // system takes it at its next update, a later step of this same thread).
    std::vector<uint8_t> now;
    uint8_t preset = 0xFF;
    state = 0;
    if (!read_settings(L, m, expect.record, now) || !rd(m, expect.record + L.slot_preset, preset) || !rd(m, expect.record, state))
        return msg = "the world's save slot record is unreadable after the store", false;
    if (now != image || preset != custom || state != dirty)
        return msg = std::string(direct ? "the record" : "the game's world settings store") +
                     " did not take the values (its save system not ready?); nothing will be written",
               false;
    msg = std::string("the world's save slot record holds them with the Custom preset and is marked for writing (") +
          (direct ? "written by Kiln: the game's own store is not known on this build" : "the game's own store") + ")";
    return true;
}

bool store_running(const Layout& L, const Memory& m, const Target& expect, const std::vector<uint8_t>& image,
                   bool& retry, std::string& msg) {
    retry = false;
    msg.clear();
    if (!L.complete() || !m.read || !m.write)
        return msg = "the running world's copy is not known on this build (settings.world_save); not written", false;
    if (image.size() != static_cast<size_t>(L.settings_size))
        return msg = "the settings image does not fit the running world's copy; not written", false;
    uint16_t current = 0, loaded_slot = 0;
    uint8_t current_set = 0;
    if (!rd(m, expect.save2 + L.s2_world_slot, current) || !rd(m, expect.save2 + L.s2_world_slot_set, current_set) ||
        !current_set || current != expect.slot)
        return msg = "the world (" + slot_words(expect.slot) +
                     ") is no longer the save system's current world; the running world's copy not written",
               false;
    // The save thread reads the copy while it saves the world, and its load resets the copy and its slot id first and
    // fills them at the end (the flag is 1 from a job's commit until it is done): wait for it before looking at the copy.
    // The world's saves are committed on this thread, so a save cannot start between this check and the writes below.
    uint32_t world_job = 0;
    if (!rd(m, expect.save2 + L.s2_world_job, world_job))
        return msg = "the save system's world job is unreadable; the running world's copy not written", false;
    if ((world_job & 0xFF) == 1)
        return retry = true, msg = "the game is loading or saving the world right now; the running world's copy not written yet",
               false;
    if (!rd(m, expect.save2 + L.s2_loaded_slot, loaded_slot))
        return msg = "the save system's copy of the running world is unreadable; not written", false;
    if (loaded_slot != expect.slot)
        return msg = "the save system runs no copy of this world (nothing else to update)", true;
    // The copy the world's own saves write: the same block and the Custom preset (without it they write no settings).
    const uint8_t custom = static_cast<uint8_t>(L.preset_custom);
    if (!m.write(expect.save2 + static_cast<uintptr_t>(L.s2_loaded_settings), image.data(), image.size()) ||
        !m.write(expect.save2 + static_cast<uintptr_t>(L.s2_loaded_preset), &custom, 1))
        return msg = "writing the running world's copy faulted: its next save writes the old values back", false;
    std::vector<uint8_t> copy(image.size());
    uint8_t preset = 0xFF;
    if (!m.read(expect.save2 + static_cast<uintptr_t>(L.s2_loaded_settings), copy.data(), copy.size()) ||
        !rd(m, expect.save2 + L.s2_loaded_preset, preset) || copy != image || preset != custom)
        return msg = "the running world's copy did not take them: its next save writes the old values back", false;
    msg = "the running world's copy holds them too, so its own saves (autosave, leaving, shutdown) keep them";
    return true;
}

std::string message(const Target& t, size_t saved, size_t changed, const std::vector<std::string>& refused,
                    const std::vector<std::string>& outside) {
    std::string s = "saved " + std::to_string(saved) + " settings (" + std::to_string(changed) + " changed) to the world " +
                    (t.name.empty() ? "in " + slot_words(t.slot) : "'" + t.name + "'") +
                    " with the Custom preset; the game stores them on its next frame and writes the world's save slot "
                    "then, so the world starts with them and its world settings show them";
    if (!refused.empty())
        s += "; not saved, the world's own settings do not hold them: " + list(refused);
    if (!outside.empty())
        s += "; outside the range Kiln knows, the game may clamp them to its own range when the world starts: " + list(outside);
    return s;
}

}  // namespace kset::world
