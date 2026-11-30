// SPDX-License-Identifier: MIT
// kiln.hooks: another module's hook at a target, found before Kiln hooks it (foreignBefore) or over Kiln's detour
// (foreignOver), and where its jump goes. Platform-free: the engine (hooks_chain.cpp) wires the Probe to guarded reads,
// the exe file's bytes, the loader and Zydis; the host test (native/core/tests/hooks_foreign_test.cpp) to a synthetic
// code buffer.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace kiln::hooks::chain {

// Where a foreign hook goes (module + offset), when it could be followed.
struct Dest {
    bool present = false;       // a jump/patch was found
    bool in_place = false;      // bytes changed but no jump decoded
    uintptr_t address = 0;      // final destination reached (0 when none)
    std::string module;         // file name of the module containing it ("" = none/unknown)
    std::string path;           // its file (module_place.h): relative to the game folder, else the full path ("" = unknown)
    uintptr_t offset = 0;       // address - module base
    bool own = false;           // the module is one of Kiln's ("kiln-*.dll")
    bool game = false;          // the jump goes into the game's own, unchanged code at `address` (module is "")
};

namespace foreign {

// How the analysis sees the process.
struct Probe {
    uintptr_t image_lo = 0, image_hi = 0;                     // the game exe's range
    bool (*read)(uintptr_t a, void* out, size_t n) = nullptr;  // live memory, guarded (false: not readable)
    bool (*module_of)(uintptr_t a, Dest& d) = nullptr;        // fills module, path, offset, own (false: in no module)
    bool (*file)(uintptr_t a, uint8_t* out, size_t n) = nullptr;  // the exe file's code at live address a (false: none)
    size_t (*insn_len)(const uint8_t* b, size_t n) = nullptr;  // length of the x64 instruction at b (0: not decodable)
    bool outside_exe(uintptr_t a) const { return a < image_lo || a >= image_hi; }
};

// How kiln.log names a jump into the game's own code.
inline std::string game_code_text(uintptr_t rva) {
    char b[32];
    std::snprintf(b, sizeof b, "0x%llx", static_cast<unsigned long long>(rva));
    return std::string("a jump into the game's own code at rva ") + b;
}

// The destination of the jump instruction in `b` (16 bytes found at `at`), or 0.
inline uintptr_t first_hop(const Probe& p, uintptr_t at, const uint8_t* b) {
    int32_t d = 0;
    if (b[0] == 0xE9 || b[0] == 0xE8) return std::memcpy(&d, b + 1, 4), at + 5 + d;
    if (b[0] == 0xEB) return at + 2 + static_cast<int8_t>(b[1]);
    if (b[0] == 0xFF && (b[1] == 0x25 || b[1] == 0x15)) {
        std::memcpy(&d, b + 2, 4);
        uint64_t t = 0;
        if (!p.read || !p.read(at + 6 + d, &t, 8)) return 0;
        return static_cast<uintptr_t>(t);
    }
    if (b[0] == 0x48 && b[1] == 0xB8 && b[10] == 0xFF && b[11] == 0xE0) {  // mov rax, imm64; jmp rax
        uint64_t t = 0;
        std::memcpy(&t, b + 2, 8);
        return static_cast<uintptr_t>(t);
    }
    if (b[0] == 0x49 && b[1] == 0xBB && b[10] == 0x41 && b[11] == 0xFF && b[12] == 0xE3) {  // mov r11, imm64; jmp r11
        uint64_t t = 0;
        std::memcpy(&t, b + 2, 8);
        return static_cast<uintptr_t>(t);
    }
    return 0;
}

// The 16 live bytes `live` at `a` (in the image) are the exe file's.
inline bool unchanged_game_code(const Probe& p, uintptr_t a, const uint8_t* live) {
    uint8_t file[16];
    return p.file && p.file(a, file, sizeof file) && !std::memcmp(live, file, sizeof file);
}

// Follows the jump in `bytes` (the 16 bytes at `at`) to the module it ends in. A jump into the game's unchanged code
// ends there (Dest::game); one into changed bytes of the image (a relay written into padding, another hook) is followed.
inline Dest analyze(const Probe& p, uintptr_t at, const uint8_t* bytes) {
    Dest d;
    uintptr_t t = first_hop(p, at, bytes);
    if (!t) {
        d.in_place = true;
        return d;
    }
    d.present = true;
    const auto module_of = [&](uintptr_t a, Dest& m) { return p.module_of && p.module_of(a, m); };
    const auto read = [&](uintptr_t a, void* out, size_t n) { return p.read && p.read(a, out, n); };
    for (int hop = 0; hop < 5; ++hop) {
        if (p.outside_exe(t) && module_of(t, d)) {
            d.address = t;
            return d;
        }
        uint8_t nb[16];
        if (!read(t, nb, sizeof nb)) break;
        // Into the game's own code, as the exe file has it: that is where the jump goes. Never followed on: a jump the
        // game's code makes there (or another module's hook on that game function) is not this patch's doing.
        if (!p.outside_exe(t) && unchanged_game_code(p, t, nb)) {
            d.game = true;
            d.address = t;
            d.offset = t - p.image_lo;
            return d;
        }
        const uintptr_t next = first_hop(p, t, nb);
        if (!next) break;
        t = next;
    }
    // A relay or trampoline outside any module (saves registers, then calls the hook). The module it belongs to is the
    // first one named by an absolute `mov r64, imm64` in its first 64 bytes, or by an indirect `call/jmp [rip+disp32]`
    // in its first 512 (safetyhook's mid-hook trampoline calls its handler that way).
    uint8_t stub[512];
    size_t got = 0;
    if (p.outside_exe(t))
        for (size_t n : {sizeof stub, size_t{128}, size_t{64}})
            if (read(t, stub, n)) {
                got = n;
                break;
            }
    for (size_t i = 0; i + 10 <= got && i + 10 <= 64; ++i) {
        if ((stub[i] & 0xF0) != 0x40 || stub[i + 1] < 0xB8 || stub[i + 1] > 0xBF) continue;
        uint64_t imm = 0;
        std::memcpy(&imm, stub + i + 2, 8);
        Dest m;
        if (module_of(static_cast<uintptr_t>(imm), m)) {
            m.present = true;
            m.address = static_cast<uintptr_t>(imm);
            return m;
        }
    }
    for (size_t i = 0; i + 6 <= got; ++i) {
        if (stub[i] != 0xFF || (stub[i + 1] != 0x15 && stub[i + 1] != 0x25)) continue;
        int32_t disp = 0;
        std::memcpy(&disp, stub + i + 2, 4);
        uint64_t slot = 0;
        if (!read(t + i + 6 + disp, &slot, 8) || !p.outside_exe(static_cast<uintptr_t>(slot))) continue;
        Dest m;
        if (module_of(static_cast<uintptr_t>(slot), m)) {
            m.present = true;
            m.address = static_cast<uintptr_t>(slot);
            return m;
        }
    }
    d.address = t;
    return d;
}

// What a new target already holds: the n (at most 16) live bytes at `at` against the exe file's. `first_foreign` is
// where the first difference Kiln did not make is (code::Registry::first_foreign_locked: Kiln's own detours and patches
// come from its table, never from what the bytes look like); n when there is none. Only such a difference is another
// module's hook. Its patch starts at the instruction of the original code that holds that byte (hooks are written over
// whole instructions), and its jump is followed from there: the game's own `call` in front of it is never taken for it.
struct Before {
    bool foreign = false;  // another module changed the code
    size_t start = 0;      // where its patch starts (offset from `at`)
    Dest dest;             // where its jump goes
};
inline Before before(const Probe& p, uintptr_t at, const uint8_t* live, const uint8_t* file, size_t n, size_t first_foreign) {
    Before b;
    if (n > 16 || first_foreign >= n) return b;
    b.foreign = true;
    // The original instructions from `at` (Kiln hooks at an instruction): the file's bytes, with room for the last one.
    uint8_t code[32] = {};
    if (!p.file || !p.file(at, code, sizeof code)) std::memcpy(code, file, n);
    size_t s = 0;
    for (;;) {
        const size_t len = p.insn_len ? p.insn_len(code + s, sizeof code - s) : 0;
        if (!len) {  // not decodable: the patch is taken to start at the changed byte
            s = first_foreign;
            break;
        }
        if (s + len > first_foreign) break;
        s += len;
    }
    b.start = s;
    uint8_t here[16] = {};
    if (!p.read || !p.read(at + s, here, sizeof here)) std::memcpy(here, live + s, n - s);
    b.dest = analyze(p, at + s, here);
    return b;
}

}  // namespace foreign
}  // namespace kiln::hooks::chain
