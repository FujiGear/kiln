// SPDX-License-Identifier: MIT
// gate: exempt lab tier (a lab-only test plugin: calls the game's combat_xp leaf with its own buffers; never shipped)
// kiln-set-labprobe: the native half of kiln-set's combat_xp lab check (docs/kiln/set.md "Lab tests"). The Lua half,
// setxplab/init.lua, registers kiln-set's real rules on the catalog target combat_xp round by round; this plugin calls
// the game's own function and reports what came back, so field writes, blocking, argument changes and the after link
// are seen on the actual function, through the actual kiln.hooks entry hook and raw link.
// Lab only: it does nothing unless <game>/kiln/control/set-labprobe.lab exists when it loads. Built by
// `native/build.sh kiln-set-labprobe` into bin/tests/set-lab/ (not bin/plugins, so tools/deploy-server.sh never ships
// it); tests/lab/stage.sh puts it, the marker and the Lua mod into a lab.
//
// The function (contracts.cpp's combat_xp, "combat XP for one player and one kill"): u32 (u32 player level,
// {u32 level; bool isSet}* victim, f32 xpMod, u32 players, context*). A leaf: no calls, no writes. With
// context+0x20 == 0 it returns 0 at once (the "no resource" path). With a resource r = *(context+0x20) it computes
//   lvl = victim.isSet ? victim.level : player level
//   m   = (lvl - player level) * r.f32[0xA0] + 1, kept within [r.f32[0xA4], r.f32[0xA8]]
//   xp  = round(max(r.f32[0xB0], 1 - (players - 1) * r.f32[0xAC]) * r.u32[0xD4] * xpMod * m * (*(context+0x90)).f32[0x48])
// (static disassembly of server 26430253, server 27054986 and client 26430625: identical code, combat_xp_static.py).
// The probe's resource: 0xA0 0.25, 0xA4 0, 0xA8 100, 0xAC 0, 0xB0 0, 0xD4 100, scale 1.0; player level 10, victim 20
// (isSet), xpMod 1, one player: xp 350. Victim 25: 475. xpMod 2: 700. Binary fractions only: exact in f32.
//
// Protocol (files in the Lua mod's folder, <game>/shrouded_engine_tweaks/mods/setxplab/; the mod and this plugin both run
// on the game's server-world thread, one after the other):
//   probe.txt    written at load: "ready rva=0x<entry> build=<link stamp> code=<state>" or "off <why>"
//   request.txt  the mod writes "<n>" to ask for round n (n > the last round answered)
//   result.txt   the answer, replaced atomically: "<n> R=<ret>/<level> Z=<ret>/<level> H=<ret>/<level> code=<state>"
//     R  the resource context, the victim in this thread's stack frame
//     Z  the zeroed context (returns 0 unless a rule changes that), the victim in this thread's stack frame
//     H  the resource context, the victim on the heap: the catalog's level field is "on the stack" only, so a field
//        rule must leave this one alone
//     code  kiln.hooks' code_state of the entry's first 16 bytes: 0 the exe's bytes, 1 Kiln's detour, 2 foreign, 3 unknown
//   A call that faults reports ret "fault" and level -1 (the plugin catches it; the game runs on).
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "kiln_api.h"
#include "services/kiln_hooks.h"

namespace {

// contracts.cpp's combat_xp pattern, byte for byte (stage.sh refuses a probe whose copy differs).
constexpr char kPattern[] =
    "4C 8B 54 24 28 0F 28 E2 4D 8B 42 20 4D 85 C0 75 03 33 C0 C3 80 7A 04 00 74 04 8B 02 EB 02 "
    "8B C1 F3 0F 10 1D ?? ?? ?? ?? 0F 57 C9 F3 41 0F 10 90 A4 00 00 00";

using XpFn = uint64_t (*)(uint32_t level, void* victim, float xpMod, uint32_t players, const void* context);

struct Victim {
    uint32_t level;
    uint8_t isSet;
    uint8_t pad[3];
};

alignas(16) uint8_t g_resource[0x100];
alignas(16) uint8_t g_scale[0x50];
alignas(16) uint8_t g_context[0xA0];       // +0x20 the resource, +0x90 the scale
alignas(16) uint8_t g_zero_context[0xA0];  // all zero: +0x20 == 0

const KilnApi* g_api = nullptr;
KilnOwner g_owner = 0;
const KilnHooksApi* g_hooks = nullptr;
XpFn g_fn = nullptr;
std::wstring g_dir;  // the Lua mod's folder, with a trailing backslash
long long g_last = 0;

void say(const std::string& text) { g_api->log(g_owner, KILN_LOG_INFO, KilnStr{text.data(), text.size()}); }

template <typename T>
void put(uint8_t* p, size_t off, T v) {
    std::memcpy(p + off, &v, sizeof v);
}

std::wstring widen(const char* s, size_t n) {
    std::wstring w(static_cast<size_t>(MultiByteToWideChar(CP_UTF8, 0, s, static_cast<int>(n), nullptr, 0)), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s, static_cast<int>(n), w.data(), static_cast<int>(w.size()));
    return w;
}

std::wstring folder(int32_t kind) {
    char buf[1024];
    size_t len = 0;
    if (g_api->path(kind, buf, sizeof buf, &len) != KILN_OK || len == 0 || len >= sizeof buf) return {};
    std::wstring w = widen(buf, len);
    if (w.back() != L'\\' && w.back() != L'/') w += L'\\';
    return w;
}

// Replaces name in the mod's folder with text (a temporary file, then a rename over it).
bool write_file(const wchar_t* name, const std::string& text) {
    const std::wstring tmp = g_dir + name + L".tmp", dst = g_dir + name;
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD n = 0;
    const bool ok = WriteFile(h, text.data(), static_cast<DWORD>(text.size()), &n, nullptr) && n == text.size();
    CloseHandle(h);
    return ok && MoveFileExW(tmp.c_str(), dst.c_str(), MOVEFILE_REPLACE_EXISTING);
}

std::string read_file(const wchar_t* name) {
    const std::wstring path = g_dir + name;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return {};
    char buf[64];
    DWORD n = 0;
    std::string s;
    if (ReadFile(h, buf, sizeof buf - 1, &n, nullptr)) s.assign(buf, n);
    CloseHandle(h);
    return s;
}

uint32_t code_state() {
    uint32_t state = 3;
    uint64_t generation = 0;
    if (g_hooks->header.size < offsetof(KilnHooksApi, code_state) + sizeof(g_hooks->code_state) || !g_hooks->code_state ||
        g_hooks->code_state(reinterpret_cast<uintptr_t>(g_fn), 16, &state, &generation) != KILN_OK)
        return 3;
    return state;
}

// One call; false if it faulted. No C++ objects here: the SEH frame needs none to unwind.
bool call_xp(Victim* v, const void* context, uint64_t* ret) {
    __try {
        *ret = g_fn(10, v, 1.0f, 1, context);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::string outcome(bool ok, uint64_t ret, const Victim& v) {
    char b[48];
    if (ok) std::snprintf(b, sizeof b, "%u/%u", static_cast<uint32_t>(ret), v.level);  // the caller keeps eax
    else std::snprintf(b, sizeof b, "fault/-1");
    return b;
}

void run_round(long long n) {
    Victim r{20, 1, {}}, z{20, 1, {}};  // in this frame: on the calling thread's stack
    Victim* h = static_cast<Victim*>(HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, sizeof(Victim)));
    if (!h) return;
    h->level = 20;
    h->isSet = 1;
    uint64_t rr = 0, zr = 0, hr = 0;
    const bool rok = call_xp(&r, g_context, &rr);
    const bool zok = call_xp(&z, g_zero_context, &zr);
    const bool hok = call_xp(h, g_context, &hr);
    char head[48];
    std::snprintf(head, sizeof head, "%lld", n);
    const std::string line = std::string(head) + " R=" + outcome(rok, rr, r) + " Z=" + outcome(zok, zr, z) + " H=" +
                             outcome(hok, hr, *h) + " code=" + std::to_string(code_state());
    HeapFree(GetProcessHeap(), 0, h);
    if (!write_file(L"result.txt", line + "\n")) return;  // asked again on the next tick
    g_last = n;
    say("set-labprobe: round " + line);
}

void KILN_CALL on_tick(const KilnTickInfo* tick, void*) {
    if (!g_fn || tick->world_kind != 0) return;
    const std::string req = read_file(L"request.txt");
    if (req.empty()) return;
    char* end = nullptr;
    const long long n = std::strtoll(req.c_str(), &end, 10);
    if (end == req.c_str() || n <= g_last) return;
    run_round(n);
}

uint32_t link_stamp() {
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(GetModuleHandleW(nullptr));
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(reinterpret_cast<const uint8_t*>(dos) + dos->e_lfanew);
    return nt->FileHeader.TimeDateStamp;
}

void KILN_CALL on_ready(void*) {
    std::string why;
    g_hooks = static_cast<const KilnHooksApi*>(g_api->service(KilnStr{KILN_HOOKS_SERVICE, sizeof(KILN_HOOKS_SERVICE) - 1}, 1));
    uintptr_t hits[2] = {};
    uint32_t count = 0;
    if (!g_hooks) {
        why = "kiln.hooks is not running";
    } else {
        const KilnResult r = g_hooks->scan(KilnStr{kPattern, sizeof kPattern - 1}, hits, 2, &count);
        if (r == KILN_ERR_NOT_FOUND || count == 0) why = "combat_xp's pattern is not in this exe";
        else if (count > 1) why = "combat_xp's pattern matches " + std::to_string(count) + " times";
        else if (r != KILN_OK || !hits[0]) why = "the scan failed (" + std::to_string(r) + ")";
    }
    if (!why.empty()) {
        write_file(L"probe.txt", "off " + why + "\n");
        say("set-labprobe: off: " + why);
        return;
    }
    g_fn = reinterpret_cast<XpFn>(hits[0]);
    char line[160];
    std::snprintf(line, sizeof line, "ready rva=0x%llx build=%u code=%u",
                  static_cast<unsigned long long>(hits[0] - g_hooks->image_base()), link_stamp(), code_state());
    write_file(L"probe.txt", std::string(line) + "\n");
    KilnHandle h = 0;
    const KilnResult t = g_api->subscribe_tick(g_owner, KILN_TICK_POST, &on_tick, nullptr, &h);
    say(std::string("set-labprobe: ") + line + " (tick " + std::to_string(t) + ")");
}

}  // namespace

extern "C" KILN_EXPORT KilnResult KILN_CALL kiln_plugin_main(const KilnApi* api, KilnOwner owner, KilnPluginInfo* info) {
    if (api->abi_version != KILN_ABI_VERSION || api->size < sizeof(KilnApi)) return KILN_ERR_UNAVAILABLE;
    g_api = api;
    g_owner = owner;
    info->id = KilnStr{"set-labprobe", 12};
    info->version = KilnStr{"0.1.0", 5};
    const std::wstring marker = folder(KILN_PATH_CONTROL) + L"set-labprobe.lab";
    if (GetFileAttributesW(marker.c_str()) == INVALID_FILE_ATTRIBUTES) {
        say("set-labprobe: inactive (no kiln/control/set-labprobe.lab: a lab-only test plugin)");
        return KILN_OK;
    }
    g_dir = folder(KILN_PATH_GAME) + L"shrouded_engine_tweaks\\mods\\setxplab\\";
    DeleteFileW((g_dir + L"request.txt").c_str());  // a round from an earlier start is not this one's
    DeleteFileW((g_dir + L"result.txt").c_str());
    put<float>(g_resource, 0xA0, 0.25f);
    put<float>(g_resource, 0xA4, 0.0f);
    put<float>(g_resource, 0xA8, 100.0f);
    put<float>(g_resource, 0xAC, 0.0f);
    put<float>(g_resource, 0xB0, 0.0f);
    put<uint32_t>(g_resource, 0xD4, 100);
    put<float>(g_scale, 0x48, 1.0f);
    put<const void*>(g_context, 0x20, g_resource);
    put<const void*>(g_context, 0x90, g_scale);
    info->on_ready = &on_ready;
    return KILN_OK;
}
