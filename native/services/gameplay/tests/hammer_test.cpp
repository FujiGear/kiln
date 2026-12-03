// SPDX-License-Identifier: MIT
// Host tests of kiln.gameplay.hammer's rules (hammer_core.cpp): set/clear/get/status and their refusals, one entry per
// player (a newer set replaces it, whoever set it), the table's bound, the lazy install at the first set (once, retried
// only for Again, final otherwise), the link's lookup (the player's material in the world it was set in, never another
// world's), the world's end and the owner's revocation, and the link's thread rules (it allocates nothing; a reader on
// another thread never sees a torn entry). Run by tests/run.sh (ASan/UBSan) and alone under TSan.
#include "hammer_core.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>

#if defined(__has_include)
#if __has_include(<sanitizer/allocator_interface.h>)
#include <sanitizer/allocator_interface.h>
#define HAVE_ALLOC_HOOKS 1
#endif
#endif

namespace hm = kg::hammer;
namespace {
int passed = 0, failed = 0;
void check(bool ok, const char* text, const std::string& detail = "") {
    std::printf("%s %s%s%s\n", ok ? "PASS" : "FAIL", text, detail.empty() ? "" : ": ", detail.c_str());
    ok ? ++passed : ++failed;
}

std::atomic<int64_t> g_now{1'000'000'000};
int64_t fake_clock() { return g_now.load(std::memory_order_relaxed); }

#ifdef HAVE_ALLOC_HOOKS
thread_local bool t_counting = false;
thread_local unsigned t_allocs = 0;
__attribute__((no_sanitize("address", "thread", "undefined"))) void on_malloc(const volatile void*, size_t) {
    if (t_counting) ++t_allocs;
}
__attribute__((no_sanitize("address", "thread", "undefined"))) void on_free(const volatile void*) {}
#endif

constexpr KilnOwner kMod = 7, kOther = 9;
constexpr uint32_t kWorld = 4;
hm::Env env(uint32_t world = kWorld) { return {world}; }

int g_installs = 0;
hm::Install installs_ok(const char**) {
    ++g_installs;
    return hm::Install::Bound;
}
hm::Install installs_again(const char** why) {
    ++g_installs;
    *why = "threads could not be checked";
    return hm::Install::Again;
}
hm::Install installs_fail(const char** why) {
    ++g_installs;
    *why = "the link could not be written";
    return hm::Install::Failed;
}

void fresh(hm::Installer installer = &installs_ok) {
    hm::reset_for_tests();
    hm::set_clock_for_tests(&fake_clock);
    hm::set_installer(installer);
    g_installs = 0;
}

KilnGameplayHammerStatus status() {
    KilnGameplayHammerStatus s{};
    s.size = sizeof s;
    hm::status(&s);
    return s;
}

void refusals() {
    fresh();
    check(hm::set(env(), 0, 5, 3) == KILN_ERR_INVALID_ARGUMENT, "set: owner 0 is an invalid argument");
    check(hm::set(env(), kMod, 0, 3) == KILN_ERR_INVALID_ARGUMENT, "set: player 0 is an invalid argument");
    check(hm::set(env(), kMod, 5, 0) == KILN_ERR_INVALID_ARGUMENT, "set: material 0 is an invalid argument");
    check(hm::set(env(), kMod, 5, 256) == KILN_ERR_INVALID_ARGUMENT, "set: material 256 is an invalid argument");
    check(hm::set(env(0), kMod, 5, 3) == KILN_GAMEPLAY_HAMMER_ERR_NO_WORLD && g_installs == 0,
          "set: no server world here (a joined client, a menu) is NO_WORLD, and installs nothing");
    hm::reset_for_tests();
    const char* why = nullptr;
    check(hm::set(env(), kMod, 5, 3) == KILN_ERR_UNAVAILABLE && !hm::usable(&why, nullptr) && why &&
              std::strstr(why, "gameplay.blueprint_material"),
          "set: unavailable on a build without the site; usable() names the sigdb feature");
    hm::unbound_reason("kiln-gameplay: the test's reason");
    check(!hm::usable(&why, nullptr) && std::strcmp(why, "kiln-gameplay: the test's reason") == 0,
          "usable: an unbound reason is the answer");

    fresh();
    KilnGameplayHammerStatus st{};
    st.size = sizeof st - 1;
    check(hm::status(&st) == KILN_ERR_INVALID_ARGUMENT && hm::status(nullptr) == KILN_ERR_INVALID_ARGUMENT,
          "status: a short or missing record is an invalid argument");
    check(hm::get(0, nullptr, nullptr) == KILN_ERR_INVALID_ARGUMENT, "get: player 0 is an invalid argument");
    check(hm::get(5, nullptr, nullptr) == KILN_ERR_NOT_FOUND, "get: no entry is not found");
    check(hm::clear(0, 5) == KILN_ERR_INVALID_ARGUMENT, "clear: owner 0 is an invalid argument");
    check(hm::clear(kMod, 5) == KILN_ERR_NOT_FOUND, "clear: no entry of the owner is not found");
    check(hm::clear(kMod, 0) == KILN_OK, "clear: player 0 with none is fine");
}

void entries() {
    fresh();
    check(hm::set(env(), kMod, 5, 3) == KILN_OK && g_installs == 1 && status().installed == 1,
          "set: the first set installs the link");
    uint32_t m = 0;
    KilnOwner by = 0;
    check(hm::get(5, &m, &by) == KILN_OK && m == 3 && by == kMod, "get: the material and who set it");
    check(hm::set(env(), kMod, 5, 200) == KILN_OK && hm::get(5, &m, nullptr) == KILN_OK && m == 200 && status().players == 1,
          "set: again replaces (one entry per player; building ids too)");
    check(hm::set(env(), kOther, 5, 12) == KILN_OK && hm::get(5, &m, &by) == KILN_OK && m == 12 && by == kOther,
          "set: another owner's newer set replaces it");
    check(hm::clear(kMod, 5) == KILN_ERR_NOT_FOUND && hm::get(5, &m, nullptr) == KILN_OK,
          "clear: an owner cannot take another owner's entry");
    check(hm::set(env(), kMod, 6, 4) == KILN_OK && hm::set(env(), kMod, 7, 4) == KILN_OK && status().players == 3,
          "set: other players get their own entries");
    check(hm::clear(kMod, 0) == KILN_OK && status().players == 1 && hm::get(5, &m, nullptr) == KILN_OK,
          "clear: player 0 takes every entry of the owner, no other");
    check(hm::clear(kOther, 5) == KILN_OK && status().players == 0, "clear: the owner's own entry");
    check(g_installs == 1, "install: once");

    fresh();
    for (KilnEntity p = 1; p <= KILN_GAMEPLAY_HAMMER_MAX_PLAYERS; ++p) hm::set(env(), kMod, p, 2);
    check(status().players == KILN_GAMEPLAY_HAMMER_MAX_PLAYERS &&
              hm::set(env(), kMod, 1000, 2) == KILN_ERR_BUFFER_TOO_SMALL,
          "set: a full table refuses a new player");
    check(hm::set(env(), kMod, 3, 9) == KILN_OK, "set: a full table still replaces a player's entry");
    hm::clear(kMod, 3);
    check(hm::set(env(), kMod, 1000, 2) == KILN_OK, "set: a freed entry takes a new player");
}

void lazy_install() {
    fresh(&installs_again);
    bool installed = true;
    check(hm::usable(nullptr, &installed) && !installed, "install: an installer waits; nothing is hooked at the start");
    check(hm::set(env(), kMod, 5, 3) == KILN_ERR_UNAVAILABLE && g_installs == 1, "install: Again refuses that set");
    check(hm::set(env(), kMod, 5, 3) == KILN_ERR_UNAVAILABLE && g_installs == 1,
          "install: a set within the retry time does not try again");
    g_now.fetch_add(hm::kInstallRetryNs);
    check(hm::set(env(), kMod, 5, 3) == KILN_ERR_UNAVAILABLE && g_installs == 2 && !hm::install_failed(),
          "install: the second attempt after the retry time");
    g_now.fetch_add(hm::kInstallRetryNs);
    const uint64_t gen = hm::generation();
    check(hm::set(env(), kMod, 5, 3) == KILN_ERR_UNAVAILABLE && g_installs == 3 && hm::install_failed() &&
              hm::generation() != gen,
          "install: the third Again is final; the row's generation moves");
    const char* why = nullptr;
    check(!hm::usable(&why, nullptr) && why && std::strstr(why, "threads"), "install: the reason is the last attempt's");
    g_now.fetch_add(hm::kInstallRetryNs);
    check(hm::set(env(), kMod, 5, 3) == KILN_ERR_UNAVAILABLE && g_installs == 3, "install: no attempt after the last");
    check(status().players == 0, "install: a refused set leaves no entry");

    fresh(&installs_fail);
    check(hm::set(env(), kMod, 5, 3) == KILN_ERR_UNAVAILABLE && hm::install_failed() && g_installs == 1,
          "install: Failed is final at once");
    check(!hm::usable(&why, nullptr) && std::strstr(why, "could not be written"), "install: with its reason");
    hm::set_installer(&installs_ok);
    check(!hm::install_failed() && hm::set(env(), kMod, 5, 3) == KILN_OK, "install: a new installer clears the failure");
}

void link() {
    fresh();
    uint8_t out = 0;
    check(!hm::substitute(kWorld, 5, &out) && !hm::any(), "link: no entry, nothing");
    hm::set(env(), kMod, 5, 17);
    check(hm::substitute(kWorld, 5, &out) && out == 17, "link: the player's material in its world");
    check(!hm::substitute(kWorld, 6, &out), "link: another player keeps the game's material");
    check(!hm::substitute(kWorld + 1, 5, &out), "link: another world's entry never applies");
    check(!hm::substitute(0, 5, &out), "link: no world, nothing");
    check(status().applied == 1, "status: applied counts what the link replaced");
    hm::set(env(kWorld + 1), kMod, 5, 18);
    check(hm::substitute(kWorld + 1, 5, &out) && out == 18 && !hm::substitute(kWorld, 5, &out),
          "link: a set in a newer world moves the entry to it");
    hm::set(env(kWorld + 1), kOther, 6, 2);
    hm::world_stopped();
    check(!hm::any() && status().players == 0 && !hm::substitute(kWorld + 1, 5, &out),
          "world: its STOPPING takes every entry");
    hm::set(env(), kMod, 5, 3);
    hm::set(env(), kOther, 6, 3);
    hm::owner_gone(kOther);
    check(hm::get(6, nullptr, nullptr) == KILN_ERR_NOT_FOUND && hm::get(5, nullptr, nullptr) == KILN_OK,
          "owner: a revoked owner's entries go, no other");
    hm::owner_gone(0);
    check(status().players == 1, "owner: owner 0 is nobody");
    check(hm::set(env(), kOther, 6, 3) == KILN_ERR_REVOKED && hm::set(env(), kMod, 6, 3) == KILN_OK,
          "set: a revoked owner is refused, no other");
    for (KilnOwner o = 100; o < 100 + hm::kRetiredKept; ++o) hm::owner_gone(o);
    check(hm::set(env(), 100, 6, 3) == KILN_ERR_REVOKED, "set: the newest revoked owners are remembered");
}

// A player's entity id is the game's slot + 1: the next player in that slot gets it. A player who leaves loses every
// entry, whoever set it (a C mod that never clears included), so the next player never builds in their material.
void player_left() {
    fresh();
    hm::set(env(), kMod, 5, 17);
    hm::set(env(), kOther, 6, 18);
    hm::player_left(5);
    uint8_t out = 0;
    check(hm::get(5, nullptr, nullptr) == KILN_ERR_NOT_FOUND && !hm::substitute(kWorld, 5, &out),
          "player: a player who leaves loses the material (the slot's next player never gets it)");
    check(hm::get(6, nullptr, nullptr) == KILN_OK && status().players == 1, "player: other players keep theirs");
    hm::player_left(0);
    hm::player_left(99);
    check(status().players == 1, "player: entity 0 or one without an entry changes nothing");
    check(hm::set(env(), kMod, 5, 3) == KILN_OK, "player: a material can be set again after the player left");
}

void link_allocates_nothing() {
#ifdef HAVE_ALLOC_HOOKS
    fresh();
    hm::set(env(), kMod, 5, 17);
    uint8_t out = 0;
    t_allocs = 0;
    t_counting = true;
    for (int i = 0; i < 1000; ++i) hm::substitute(kWorld, 5, &out);
    t_counting = false;
    check(t_allocs == 0, "link: allocates nothing", std::to_string(t_allocs) + " allocations");
#endif
}

void no_torn_entries() {
    fresh();
    std::atomic<bool> stop{false};
    std::atomic<int> torn{0};
    std::thread reader([&] {
        uint8_t out = 0;
        while (!stop.load(std::memory_order_relaxed))
            for (KilnEntity p = 1; p <= 8; ++p)
                if (hm::substitute(kWorld, p, &out) && out != static_cast<uint8_t>(p * 10 + 1) &&
                    out != static_cast<uint8_t>(p * 10 + 2))
                    torn.fetch_add(1);
    });
    for (int i = 0; i < 20000; ++i) {
        const KilnEntity p = 1 + i % 8;
        hm::set(env(), (i & 1) ? kMod : kOther, p, p * 10 + 1 + (i & 1));
        if (i % 7 == 0) hm::clear((i & 1) ? kMod : kOther, p);
        if (i % 1000 == 0) hm::world_stopped();
    }
    stop.store(true);
    reader.join();
    check(torn.load() == 0, "link: a reader on another thread never sees a torn entry", std::to_string(torn.load()));
}

}  // namespace

int main() {
#ifdef HAVE_ALLOC_HOOKS
    __sanitizer_install_malloc_and_free_hooks(&on_malloc, &on_free);
#endif
    refusals();
    entries();
    lazy_install();
    link();
    player_left();
    link_allocates_nothing();
    no_torn_entries();
    std::printf("%d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
