// SPDX-License-Identifier: MIT
// Host test of the foreign-hook diagnosis (services/hooks_foreign.h with the code registry's first_foreign_locked,
// services/hooks_code.h) on a synthetic process: a fake game image, two fake modules and relay memory outside any module,
// each with its live bytes and (for the image) the exe file's. Instruction lengths come from the vendored Zydis.
//   native/core/tests/test-hooks-foreign.sh
// The call site is the client's own: rva 0x28bf28 of enshrouded.exe 26430625 holds `call 0x95f7f0` (E8 C3 38 6D 00) in
// the exe file, followed by `mov rsi, [rsp+0x220]` at 0x28bf2d, where Kiln places its own neighbouring hook (XHL
// Planting Assistant's paired call-site hooks). The callee 0x95f7f0 is hooked by another module (creative.dll).
#include "services/hooks_code.h"
#include "services/hooks_foreign.h"

// Zydis.h repeats the static-build defines the build already passes on the command line.
#pragma push_macro("ZYDIS_STATIC_BUILD")
#pragma push_macro("ZYCORE_STATIC_BUILD")
#undef ZYDIS_STATIC_BUILD
#undef ZYCORE_STATIC_BUILD
#include "Zydis.h"
#pragma pop_macro("ZYCORE_STATIC_BUILD")
#pragma pop_macro("ZYDIS_STATIC_BUILD")

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace kiln::hooks;
using chain::Dest;
namespace foreign = chain::foreign;

namespace {
int passed = 0, failed = 0;
void check(bool ok, const std::string& text, const std::string& detail = "") {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", text.c_str(), detail.empty() ? "" : ": ", detail.c_str());
    ok ? ++passed : ++failed;
}

// ---- the synthetic process ----
constexpr uintptr_t kImage = 0x140000000, kImageSize = 0x2a3e000;  // the client's image range
constexpr uintptr_t kSite = kImage + 0x28bf28;                       // the game's `call 0x95f7f0`
constexpr uintptr_t kCallee = kImage + 0x95f7f0;
constexpr uintptr_t kGameCode = kImage + 0x500000;                   // a game function nobody changed
constexpr uintptr_t kCave = kImage + 0x600000;                       // int3 padding a module wrote a relay into
constexpr uintptr_t kKilnStub = kImage + kImageSize + 0x10000;       // Kiln's entry stub (its arena: no module)
constexpr uintptr_t kRelay = kImage + kImageSize + 0x20000;          // another module's relay (no module)
constexpr uintptr_t kCreative = 0x7ff810000000, kForeign = 0x7ff820000000;

// The client's file bytes at rva 0x28bf28 (static read of enshrouded.exe 26430625).
constexpr uint8_t kSiteBytes[16] = {0xE8, 0xC3, 0x38, 0x6D, 0x00, 0x48, 0x8B, 0xB4,
                                    0x24, 0x20, 0x02, 0x00, 0x00, 0x8B, 0x08, 0x85};

struct Region {
    uintptr_t base;
    std::vector<uint8_t> live, file;  // file empty: not part of the exe
    std::string module;               // "" = in no module (or the exe)
};
std::vector<Region> regions;

Region* region_of(uintptr_t a, size_t n) {
    for (Region& r : regions)
        if (a >= r.base && a - r.base <= r.live.size() && n <= r.live.size() - (a - r.base)) return &r;
    return nullptr;
}
bool read_live(uintptr_t a, void* out, size_t n) {
    Region* r = region_of(a, n);
    if (!r) return false;
    std::memcpy(out, r->live.data() + (a - r->base), n);
    return true;
}
bool read_file(uintptr_t a, uint8_t* out, size_t n) {
    Region* r = region_of(a, n);
    if (!r || r->file.empty()) return false;
    std::memcpy(out, r->file.data() + (a - r->base), n);
    return true;
}
bool module_of(uintptr_t a, Dest& d) {
    for (const Region& r : regions)
        if (!r.module.empty() && a >= r.base && a - r.base < r.live.size()) {
            d.module = r.module;
            d.offset = a - r.base;
            d.path = r.module;
            d.own = r.module.rfind("kiln-", 0) == 0;
            return true;
        }
    return false;
}
size_t insn_len(const uint8_t* b, size_t n) {
    ZydisDecoder dec{};
    if (!ZYAN_SUCCESS(ZydisDecoderInit(&dec, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64))) return 0;
    ZydisDecodedInstruction in{};
    if (!ZYAN_SUCCESS(ZydisDecoderDecodeInstruction(&dec, nullptr, b, n, &in))) return 0;
    return in.length;
}
foreign::Probe probe() {
    foreign::Probe p;
    p.image_lo = kImage;
    p.image_hi = kImage + kImageSize;
    p.read = &read_live;
    p.module_of = &module_of;
    p.file = &read_file;
    p.insn_len = &insn_len;
    return p;
}

void put(Region& r, uintptr_t a, const std::vector<uint8_t>& b) { std::memcpy(r.live.data() + (a - r.base), b.data(), b.size()); }
std::vector<uint8_t> rel(uint8_t op, uintptr_t at, uintptr_t to) {  // E8/E9 rel32
    const int32_t d = static_cast<int32_t>(static_cast<int64_t>(to) - static_cast<int64_t>(at + 5));
    std::vector<uint8_t> v{op, 0, 0, 0, 0};
    std::memcpy(v.data() + 1, &d, 4);
    return v;
}
std::vector<uint8_t> abs_jmp(uintptr_t to) {  // FF 25 00000000 <abs64>
    std::vector<uint8_t> v{0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    std::memcpy(v.data() + 6, &to, 8);
    return v;
}
std::vector<uint8_t> mov_rax_jmp(uintptr_t to) {  // mov rax, imm64; jmp rax
    std::vector<uint8_t> v{0x48, 0xB8, 0, 0, 0, 0, 0, 0, 0, 0, 0xFF, 0xE0};
    std::memcpy(v.data() + 2, &to, 8);
    return v;
}

// A fresh process: the game image as in the exe file, the callee hooked by creative.dll (14-byte absolute jmp, as a
// module loaded before Kiln leaves it), the modules and the relay memory.
void reset() {
    regions.clear();
    // only the pages the tests touch are backed; each is its own region of the image (file and live)
    for (uintptr_t page : {kSite & ~uintptr_t{0xFFF}, kCallee & ~uintptr_t{0xFFF}, kGameCode, kCave}) {
        Region r{page, std::vector<uint8_t>(0x1000, 0xCC), {}, ""};
        r.file = r.live;
        regions.push_back(std::move(r));
    }
    Region& site = *region_of(kSite, 16);
    std::memcpy(site.file.data() + (kSite - site.base), kSiteBytes, sizeof kSiteBytes);
    std::memcpy(site.live.data() + (kSite - site.base), kSiteBytes, sizeof kSiteBytes);
    Region& callee = *region_of(kCallee, 16);
    const std::vector<uint8_t> prologue{0x40, 0x53, 0x48, 0x83, 0xEC, 0x60, 0x33, 0xC0, 0x44, 0x89, 0x4C, 0x24, 0x30, 0x44, 0x8B, 0x0D};
    std::memcpy(callee.file.data() + (kCallee - callee.base), prologue.data(), prologue.size());
    std::memcpy(callee.live.data() + (kCallee - callee.base), prologue.data(), prologue.size());
    put(callee, kCallee, abs_jmp(kCreative + 0x16d97));  // creative.dll hooks the callee
    Region& game = *region_of(kGameCode, 16);
    const std::vector<uint8_t> fn{0x48, 0x89, 0x5C, 0x24, 0x08, 0x57, 0x48, 0x83, 0xEC, 0x20, 0x8B, 0xD9, 0xE8, 0, 0, 0};
    std::memcpy(game.file.data(), fn.data(), fn.size());
    std::memcpy(game.live.data(), fn.data(), fn.size());
    regions.push_back({kKilnStub, std::vector<uint8_t>(0x1000, 0xCC), {}, ""});
    regions.push_back({kRelay, std::vector<uint8_t>(0x1000, 0xCC), {}, ""});
    regions.push_back({kCreative, std::vector<uint8_t>(0x40000, 0xC3), {}, "creative.dll"});
    regions.push_back({kForeign, std::vector<uint8_t>(0x10000, 0xC3), {}, "foreign.dll"});
}

// Kiln's own mid hook at the call site's neighbour X + 5 (`mov rsi, [rsp+0x220]`, 8 bytes): safetyhook's E9 to the
// entry stub and three nops, recorded in the code registry as hooks_chain.cpp's target_for records it.
void kiln_hook_neighbour(code::Registry& reg) {
    Region& site = *region_of(kSite, 16);
    std::vector<uint8_t> installed = rel(0xE9, kSite + 5, kKilnStub);
    installed.insert(installed.end(), {0x90, 0x90, 0x90});
    const std::vector<uint8_t> original(kSiteBytes + 5, kSiteBytes + 13);
    auto guard = reg.lock();
    reg.add_locked(kSite + 5, original, installed, true);
    put(site, kSite + 5, installed);
}

// What target_for decides for a new target at `at`: the 16 live bytes against the file's, with Kiln's own records
// taken out.
foreign::Before diagnose(code::Registry& reg, uintptr_t at) {
    uint8_t live[16] = {}, file[16] = {};
    const bool ok = read_live(at, live, 16) && read_file(at, file, 16);
    check(ok, "the synthetic site is readable (live and file)");
    auto guard = reg.lock();
    const size_t k = reg.first_foreign_locked(at, file, live, 16);
    return foreign::before(probe(), at, live, file, 16, k);
}

std::string text(const foreign::Before& b) {
    std::string s = b.foreign ? "foreign" : "not foreign";
    s += ", start " + std::to_string(b.start) + ", module '" + b.dest.module + "'";
    if (b.dest.game) s += ", game";
    if (b.dest.in_place) s += ", in place";
    char a[32];
    std::snprintf(a, sizeof a, "%llx", static_cast<unsigned long long>(b.dest.address));
    return s + ", address 0x" + a;
}

void test_kiln_neighbour_is_not_foreign() {
    std::puts("-- (1) the game's own call at X, Kiln's own hook at X + 5: no clash");
    reset();
    code::Registry reg;
    kiln_hook_neighbour(reg);
    const foreign::Before b = diagnose(reg, kSite);
    check(!b.foreign, "Kiln's own patch 5 bytes after the game's `call` is not another module's hook", text(b));
    check(b.dest.module != "creative.dll", "the callee's hooker (creative.dll) is never named for an unmodified call", text(b));
    // the same bytes without Kiln's record: Kiln did not write them, so they are someone else's patch at X + 5 (decided
    // by the code registry's table, not by what the bytes look like); its jump is followed from X + 5, not from the call
    reset();
    code::Registry none;
    put(*region_of(kSite, 16), kSite + 5, [] {
        std::vector<uint8_t> v = rel(0xE9, kSite + 5, kKilnStub);
        v.insert(v.end(), {0x90, 0x90, 0x90});
        return v;
    }());
    const foreign::Before u = diagnose(none, kSite);
    check(u.foreign && u.start == 5 && u.dest.address == kKilnStub && u.dest.module.empty(),
          "the same jmp without Kiln's record is foreign, starts at X + 5 and is followed from there", text(u));
}

void test_foreign_patch_names_its_destination() {
    std::puts("-- (2) another module's jmp: named by the module its jump goes to");
    reset();
    code::Registry reg;
    // at X + 5: E9 to a relay outside any module that goes on into foreign.dll
    Region& relay = *region_of(kRelay, 16);
    put(relay, kRelay, mov_rax_jmp(kForeign + 0x1234));
    std::vector<uint8_t> patch = rel(0xE9, kSite + 5, kRelay);
    patch.insert(patch.end(), {0x90, 0x90, 0x90});
    put(*region_of(kSite, 16), kSite + 5, patch);
    const foreign::Before b = diagnose(reg, kSite);
    check(b.foreign && b.start == 5 && b.dest.present && b.dest.module == "foreign.dll" && b.dest.offset == 0x1234,
          "a foreign jmp at X + 5 is reported with its destination's module (foreign.dll+0x1234)", text(b));
    check(b.dest.module != "creative.dll", "not with the owner of the game call's callee", text(b));
    // over the call itself (X): the same
    reset();
    put(*region_of(kRelay, 16), kRelay, mov_rax_jmp(kForeign + 0x1234));
    put(*region_of(kSite, 16), kSite, rel(0xE9, kSite, kRelay));
    const foreign::Before c = diagnose(reg, kSite);
    check(c.foreign && c.start == 0 && c.dest.module == "foreign.dll" && c.dest.offset == 0x1234,
          "a foreign jmp over the call itself: foreign.dll+0x1234", text(c));
    // next to Kiln's own hook: Kiln's bytes at X + 5 are taken out, the foreign patch at X + 13 is still found
    reset();
    code::Registry kiln;
    kiln_hook_neighbour(kiln);
    put(*region_of(kSite, 16), kSite + 13, {0x90, 0x90});
    const foreign::Before d = diagnose(kiln, kSite);
    check(d.foreign && d.start == 13 && d.dest.in_place && !d.dest.present,
          "beside Kiln's own hook, another module's in-place change at X + 13 is still foreign (at its instruction)", text(d));
}

void test_overlapping_records_do_not_hide_foreign_bytes() {
    std::puts("-- overlapping records explain only the bytes Kiln actually wrote");
    const uint8_t file[]{0x10, 0x20, 0x30, 0x40};
    const std::vector<uint8_t> original(file, file + sizeof file), first{0x11, 0x21, 0x31, 0x41};
    const std::vector<uint8_t> second{0x22, 0x32};
    code::Registry reg;
    auto guard = reg.lock();
    reg.add_locked(kSite, original, first, true);
    reg.add_locked(kSite + 1, {first[1], first[2]}, second, true);
    uint8_t live[]{first[0], second[0], second[1], first[3]};
    check(reg.first_foreign_locked(kSite, file, live, sizeof live) == sizeof live,
          "two overlapping Kiln layers unwind to the file byte by byte");
    live[2] = 0x99;
    check(reg.first_foreign_locked(kSite, file, live, sizeof live) == 2,
          "a foreign byte over both Kiln layers is not hidden by their ranges");
    code::Registry chained;
    auto chain_guard = chained.lock();
    chained.add_locked(kSite, {0x90, file[1], file[2], file[3]}, first, true);
    check(chained.first_foreign_locked(kSite, file, first.data(), first.size()) == 0,
          "a foreign byte Kiln chained over is still foreign after unwinding");
    for (bool mismatched_size : {false, true}) {
        code::Registry unknown;
        auto unknown_guard = unknown.lock();
        unknown.add_locked(kSite, mismatched_size ? std::vector<uint8_t>{file[0]} : original,
                           first, mismatched_size);
        check(unknown.first_foreign_locked(kSite, file, live, sizeof live) < sizeof live,
              mismatched_size ? "an incomplete record cannot hide a foreign patch overlapping it"
                              : "an unknown detour cannot hide a foreign patch overlapping it");
    }
}

void test_foreign_patch_into_the_game() {
    std::puts("-- (3) a foreign patch into the game's own code");
    reset();
    code::Registry reg;
    std::vector<uint8_t> patch = rel(0xE9, kSite + 5, kGameCode);
    patch.insert(patch.end(), {0x90, 0x90, 0x90});
    put(*region_of(kSite, 16), kSite + 5, patch);
    const foreign::Before b = diagnose(reg, kSite);
    check(b.foreign && b.start == 5 && b.dest.present && b.dest.game && b.dest.module.empty() && b.dest.address == kGameCode,
          "a foreign jmp into unchanged game code is \"the game's own code\"", text(b));
    check(foreign::game_code_text(b.dest.address - kImage) == "a jump into the game's own code at rva 0x500000",
          "kiln.log's words for it", foreign::game_code_text(b.dest.address - kImage));
    check(b.dest.offset == kGameCode - kImage, "hooks.json's destination offset is the game's RVA, not zero");
    // Unchanged game code may itself start with a call or jump to a hooked function. It is still the destination;
    // that original transfer must not be followed and blamed on the callee's hooker.
    for (uint8_t op : {uint8_t{0xE8}, uint8_t{0xE9}}) {
        Region& game = *region_of(kGameCode, 16);
        put(game, kGameCode, rel(op, kGameCode, kCallee));
        game.file = game.live;
        const foreign::Before stop = diagnose(reg, kSite);
        check(stop.dest.game && stop.dest.address == kGameCode && stop.dest.module.empty(),
              "an unchanged game call/jump at the destination is never followed", text(stop));
    }
    // the call's displacement rewritten (a call-site redirect): the patch starts at the call, its new callee is game code
    reset();
    put(*region_of(kSite, 16), kSite, rel(0xE8, kSite, kGameCode));
    const foreign::Before c = diagnose(reg, kSite);
    check(c.foreign && c.start == 0 && c.dest.game && c.dest.address == kGameCode,
          "a call redirected to other game code: the game's own code, never the old callee's hooker", text(c));
    // a jump into the image whose bytes were changed (a relay written into int3 padding) is followed on
    reset();
    put(*region_of(kCave, 16), kCave, mov_rax_jmp(kForeign + 0x40));
    patch = rel(0xE9, kSite + 5, kCave);
    patch.insert(patch.end(), {0x90, 0x90, 0x90});
    put(*region_of(kSite, 16), kSite + 5, patch);
    const foreign::Before d = diagnose(reg, kSite);
    check(d.foreign && !d.dest.game && d.dest.module == "foreign.dll" && d.dest.offset == 0x40,
          "a jump into changed bytes of the image (a relay in padding) is followed to its module", text(d));
}

void test_static_site() {
    std::puts("-- the client's call site");
    check(insn_len(kSiteBytes, sizeof kSiteBytes) == 5 && insn_len(kSiteBytes + 5, 11) == 8,
          "rva 0x28bf28: a 5-byte call, then the 8-byte `mov rsi, [rsp+0x220]` Kiln hooks at 0x28bf2d");
    foreign::Probe p = probe();
    check(foreign::first_hop(p, kSite, kSiteBytes) == kCallee, "the call goes to rva 0x95f7f0");
}
}  // namespace

int main() {
    test_static_site();
    test_kiln_neighbour_is_not_foreign();
    test_foreign_patch_names_its_destination();
    test_overlapping_records_do_not_hide_foreign_bytes();
    test_foreign_patch_into_the_game();
    std::printf("hooks_foreign_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
