// SPDX-License-Identifier: MIT
// kiln.content: the guards' code bytes go through kiln.internal.hooks v2 (guard_code.h, game.cpp patch_code_byte), on the
// host over a fake table and a made-up code byte. Switching a guard on asks patch_code(owner, address, {0xEB}, 1);
// switching it off undoes that patch with unpatch_code; without the table (or a v1 one), or when kiln.hooks refuses, the
// byte is written directly and kiln.log gets one warning, so hosted ShroudForge breaking is never silent.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "../guard_code.h"

namespace {
int g_pass = 0, g_fail = 0;
void check(bool ok, const char* what, const std::string& detail = "") {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", what, detail.empty() ? "" : ": ", detail.c_str());
    ok ? ++g_pass : ++g_fail;
}

uint8_t g_code[16];  // the game's code; the guard's byte at g_code[5]
const uintptr_t kAt = reinterpret_cast<uintptr_t>(&g_code[5]);
constexpr uint64_t kOwner = 7;

// the fake kiln.hooks: it writes the bytes itself and keeps the bytes it replaced, like kiln.hooks patch / unpatch
struct Call {
    uint64_t owner;
    uintptr_t address;
    std::vector<uint8_t> bytes;
};
std::vector<Call> g_patched;
std::vector<KilnHandle> g_unpatched;
KilnResult g_patch_result = KILN_OK;
struct Held {
    KilnHandle handle;
    uintptr_t address;
    uint8_t replaced;
};
std::vector<Held> g_held;
KilnHandle g_next = 100;

KilnResult KILN_CALL fake_patch_code(uint64_t owner, uintptr_t address, const void* bytes, size_t n, KilnHandle* out) {
    const auto* b = static_cast<const uint8_t*>(bytes);
    g_patched.push_back({owner, address, std::vector<uint8_t>(b, b + n)});
    if (g_patch_result != KILN_OK) return g_patch_result;
    g_held.push_back({++g_next, address, *reinterpret_cast<uint8_t*>(address)});
    std::memcpy(reinterpret_cast<void*>(address), bytes, n);
    *out = g_next;
    return KILN_OK;
}
KilnResult KILN_CALL fake_unpatch_code(KilnHandle handle) {
    g_unpatched.push_back(handle);
    for (auto it = g_held.begin(); it != g_held.end(); ++it)
        if (it->handle == handle) {
            *reinterpret_cast<uint8_t*>(it->address) = it->replaced;
            g_held.erase(it);
            return KILN_OK;
        }
    return KILN_ERR_NOT_FOUND;
}

KilnHooksInternalApi table() {
    KilnHooksInternalApi t{};
    t.header.size = sizeof t;
    t.header.version = KILN_HOOKS_INTERNAL_VERSION;
    t.patch_code = &fake_patch_code;
    t.unpatch_code = &fake_unpatch_code;
    return t;
}

// game memory, read and written directly (game.cpp: rdv and write_code_byte)
int g_writes = 0;
std::vector<std::string> g_warnings;
bool rd(uintptr_t at, uint8_t& v) {
    v = *reinterpret_cast<const uint8_t*>(at);
    return true;
}
bool wr(uintptr_t at, uint8_t v) {
    ++g_writes;
    *reinterpret_cast<uint8_t*>(at) = v;
    return true;
}
void warn(const char* text) { g_warnings.emplace_back(text); }

bool set(kc::guard_code::State& state, const KilnHooksInternalApi* t, bool on) {
    return on ? kc::guard_code::patch_byte(state, t, kOwner, kAt, 0x76, 0xEB, rd, wr, warn)
              : kc::guard_code::patch_byte(state, t, kOwner, kAt, 0xEB, 0x76, rd, wr, warn);
}
void reset() {
    std::memset(g_code, 0x90, sizeof g_code);
    g_code[5] = 0x76;  // jbe: the game cuts the stack down
    g_patched.clear();
    g_unpatched.clear();
    g_held.clear();
    g_patch_result = KILN_OK;
    g_writes = 0;
    g_warnings.clear();
}
}  // namespace

int main() {
    std::puts("== the stack guard through kiln.hooks");
    {
        reset();
        kc::guard_code::State state;
        const KilnHooksInternalApi t = table();
        check(set(state, &t, true) && g_code[5] == 0xEB, "guard on: the byte is 0xEB");
        check(g_patched.size() == 1 && g_patched[0].owner == kOwner && g_patched[0].address == kAt &&
                  g_patched[0].bytes == std::vector<uint8_t>{0xEB},
              "...through patch_code(owner, the guard's address, {0xEB}, 1)");
        check(g_writes == 0 && g_warnings.empty() && state.patches.size() == 1, "...no direct write, no warning");
        check(set(state, &t, true) && g_patched.size() == 1 && g_writes == 0, "on again: nothing to do");
        check(set(state, &t, false) && g_code[5] == 0x76, "guard off: the byte is 0x76 again");
        check(g_unpatched == std::vector<KilnHandle>{g_next} && g_patched.size() == 1 && g_writes == 0,
              "...through unpatch_code(the patch's handle): no new patch, no direct write");
        check(state.patches.empty() && g_held.empty() && g_warnings.empty(), "...the patch is gone on both sides");
        check(set(state, &t, true) && set(state, &t, false) && g_patched.size() == 2 && g_unpatched.size() == 2 &&
                  g_code[5] == 0x76 && g_writes == 0,
              "on and off again: one more patch and one more undo");
        g_code[5] = 0x00;
        check(!set(state, &t, true) && !set(state, &t, false) && g_patched.size() == 2 && g_writes == 0,
              "a byte that is neither: refused, nothing written");
    }
    std::puts("== without kiln.hooks' table: a direct write and a warning");
    {
        reset();
        kc::guard_code::State state;
        check(set(state, nullptr, true) && g_code[5] == 0xEB && g_writes == 1 && g_patched.empty(),
              "no table: guard on writes the byte directly");
        check(g_warnings.size() == 1 && g_warnings[0].find("not there") != std::string::npos &&
                  g_warnings[0].find("ShroudForge") != std::string::npos,
              "...and warns that hosted ShroudForge reads it as another module's change",
              g_warnings.empty() ? "" : g_warnings[0]);
        check(set(state, nullptr, false) && g_code[5] == 0x76 && g_writes == 2 && g_warnings.size() == 1,
              "...off writes it back directly, without a second warning");
        reset();
        kc::guard_code::State v1_state;
        KilnHooksInternalApi v1 = table();
        v1.header.size = offsetof(KilnHooksInternalApi, patch_code);  // kiln.internal.hooks v1: no patch_code
        check(set(v1_state, &v1, true) && g_writes == 1 && g_patched.empty() && g_warnings.size() == 1,
              "a v1 table (shorter, no patch_code): a direct write and the warning, its members never called");
        KilnHooksInternalApi holes = table();
        holes.unpatch_code = nullptr;
        check(kc::guard_code::usable(&holes) == nullptr && kc::guard_code::usable(nullptr) == nullptr,
              "a table without unpatch_code is not used either");
    }
    std::puts("== kiln.hooks refuses: a direct write and a warning");
    {
        reset();
        kc::guard_code::State state;
        const KilnHooksInternalApi t = table();
        g_patch_result = KILN_ERR_UNAVAILABLE;
        check(set(state, &t, true) && g_code[5] == 0xEB && g_writes == 1 && g_patched.size() == 1 && state.patches.empty(),
              "refused: guard on writes the byte directly");
        check(g_warnings.size() == 1 && g_warnings[0].find("did not record") != std::string::npos &&
                  g_warnings[0].find("result 3") != std::string::npos,
              "...and warns once, with kiln.hooks' result", g_warnings.empty() ? "" : g_warnings[0]);
        check(set(state, &t, false) && g_code[5] == 0x76 && g_unpatched.empty() && g_warnings.size() == 1,
              "...off: no patch of ours to undo, patch_code asked again and the byte written directly, no second warning");
    }
    std::printf("guard-code: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
