// SPDX-License-Identifier: MIT
// emf_gate_probe: an EMF mod (EMF C API, emf_api.h only) for G5b's lab (dev.32 round 3, the Gate): what an old EMF package
// does, so the lab can see kiln.gate name it "emf:<package>". Once per world (a marker file next to its DLL keeps it from
// doing it again after a restart), ~10 s after the server world steps:
//  - world_setting_set("enemyDamageFactor", 8, no EMF_WS_PERSIST): outside the game's own range (2.5), so kiln.settings keeps
//    a widened bound for the package and kiln-emf submits it at the next start (the value a Settings.Save() kept is not
//    clamped when the world loads);
//  - world_setting_set("enemyHealthFactor", 1.5): inside the range, for the removal check (a later start without the package
//    puts the world's own value back);
//  - an in-place write through get_component's pointer (CurrentTransform's x of the first entity that has one, or of a Vukah
//    it spawns for that in a lab world nobody walks; +1 raw unit, a fraction of a nanometre), undone one callback later:
//    kiln-emf attributes both by diff (one raw row, two writes).
// Logs "emf-gate-probe: ..." lines. A copy in a folder whose name ends in "_idle" does nothing (the lab keeps one installed
// so kiln-emf, which then hosts a package, can say the other one was uninstalled). Not for real servers.
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "emf/emf_api.h"

namespace {

const EmfApi* A = nullptr;
constexpr const char* kMod = "emf_gate_probe";
bool g_idle = false;
std::wstring g_marker;
uint64_t g_ticks = 0;
int g_phase = 0, g_wait = 0;
uint32_t g_entity = 0;
bool g_spawned = false;  // no entity had a transform (a lab world nobody walks): a Vukah spawned for the write, destroyed after
// "d5d05217-52dc-467a-9192-26b4f661d8d9" (Enemy_Vukah_Melee) in the game's (Windows) byte order, as emf_probe has it
const uint8_t kVukah[16] = {0x17, 0x52, 0xd0, 0xd5, 0xdc, 0x52, 0x7a, 0x46, 0x91, 0x92, 0x26, 0xb4, 0xf6, 0x61, 0xd8, 0xd9};


uint32_t fnv(const char* s) {
    uint32_t h = 0x811c9dc5u;
    while (*s) h = (h ^ static_cast<uint8_t>(*s++)) * 0x01000193u;
    return h;
}
uint32_t comp(const char* name) { return fnv((std::string("keen::ecs::") + name).c_str()); }

bool write_in_place(EmfWorld* w, int64_t delta) {
    uint64_t size = 0;
    auto* t = g_entity ? static_cast<int64_t*>(A->get_component(w, comp("CurrentTransform"), g_entity, &size)) : nullptr;
    if (!t || size != 56) return false;
    t[0] += delta;  // in place, as EMF mods write
    return true;
}

struct Find {
    EmfWorld* w;
    uint32_t found;
};
void find_cb(uint32_t entity, void* user) {
    auto* f = static_cast<Find*>(user);
    uint64_t size = 0;
    if (!f->found && A->get_component(f->w, comp("CurrentTransform"), entity, &size) && size == 56) f->found = entity;
}

void on_tick(EmfWorld* w, void*) {
    if (g_idle || A->world_kind(w) != EMF_WORLD_SERVER || g_phase == 3) return;  // 3: done
    if (++g_ticks < 250) return;
    if (g_phase == 0) {
        g_phase = 1;
        if (GetFileAttributesW(g_marker.c_str()) != INVALID_FILE_ATTRIBUTES) {
            A->log(kMod, "emf-gate-probe: already done for this world (marker), nothing written");
            g_phase = 3;
            return;
        }
        const bool a = A->world_setting_set("enemyDamageFactor", 8.0, 0);
        const bool b = A->world_setting_set("enemyHealthFactor", 1.5, 0);
        A->log(kMod, "emf-gate-probe: world_setting_set enemyDamageFactor 8 (no EMF_WS_PERSIST) %s, enemyHealthFactor 1.5 %s",
               a ? "queued" : "REFUSED", b ? "queued" : "REFUSED");
        g_phase = 5;  // the world's entities arrive once it runs (kiln.spawn: "world is running"): look each step from now
    }
    if (g_phase == 5) {
        Find f{w, 0};
        A->for_each_entity(w, &find_cb, &f);
        g_entity = f.found;
        if (g_entity) {
            g_phase = 1;
        } else if (g_ticks < 2000) {
            return;
        } else {
            g_entity = A->spawn(w, kVukah, 0.0, 300.0, 0.0);
            g_spawned = g_entity != 0;
            A->log(kMod, "emf-gate-probe: no entity with a CurrentTransform in this world: spawned a Vukah (%u) for the write", g_entity);
            g_phase = 10;
            return;
        }
    }
    if (g_phase == 10 && ++g_wait < 10) return;  // its components exist from the next steps on
    if (g_phase == 1 || g_phase == 10) {
        if (write_in_place(w, 1))
            A->log(kMod, "emf-gate-probe: wrote CurrentTransform of entity %u in place (+1 raw unit of x)", g_entity);
        else
            A->log(kMod, "emf-gate-probe: FAIL entity %u has no CurrentTransform", g_entity);
        g_phase = 11;
        return;
    }
    if (g_phase == 11) {
        g_phase = 2;
        write_in_place(w, -1);  // undone in the next callback
        if (g_spawned) A->destroy(w, g_entity);
        if (HANDLE h = CreateFileW(g_marker.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            h != INVALID_HANDLE_VALUE)
            CloseHandle(h);
        A->log(kMod, "emf-gate-probe: done (entity %u's CurrentTransform back, marker written)", g_entity);
        g_phase = 3;
    }
}

}  // namespace

extern "C" __declspec(dllexport) bool emf_mod_load(const EmfApi* api) {
    if (!api || api->version < 40 || api->size < sizeof(EmfApi)) return false;
    A = api;
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&emf_mod_load), &self);
    wchar_t path[MAX_PATH] = {};
    GetModuleFileNameW(self, path, MAX_PATH);
    std::wstring dir(path);
    dir = dir.substr(0, dir.find_last_of(L"\\/"));
    const std::wstring folder = dir.substr(dir.find_last_of(L"\\/") + 1);
    g_idle = folder.size() >= 5 && folder.compare(folder.size() - 5, 5, L"_idle") == 0;
    g_marker = dir + L"\\gate-probe.done";
    api->log(kMod, "emf-gate-probe: loaded%s", g_idle ? " (idle copy: does nothing)" : "");
    if (!g_idle) api->on_tick(&on_tick, nullptr);
    return true;
}
