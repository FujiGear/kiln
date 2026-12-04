// SPDX-License-Identifier: MIT
// kiln.gameplay.hammer's rules (hammer_core.h says what and how).
#include "hammer_core.h"

#include <atomic>
#include <chrono>
#include <mutex>

namespace kg::hammer {
namespace {

constexpr uint32_t kSlots = KILN_GAMEPLAY_HAMMER_MAX_PLAYERS;
constexpr uint32_t kWorldMask = 0xffffffu;  // the world session's low 24 bits in a word

const char* const kUnbound =
    "no verified hammer material site on this game build: sigdb has no gameplay.blueprint_material (PlaceBlueprint's "
    "load of the material item's voxel material) for it";
const char* const kInstallFailed = "hooking the hammer's material failed (kiln-gameplay's log says why)";

constexpr uint64_t pack(KilnEntity player, uint32_t world, uint32_t material) {
    return static_cast<uint64_t>(player) << 32 | static_cast<uint64_t>(world & kWorldMask) << 8 | (material & 0xffu);
}
constexpr KilnEntity player_of(uint64_t w) { return static_cast<KilnEntity>(w >> 32); }
constexpr uint32_t world_of(uint64_t w) { return static_cast<uint32_t>(w >> 8) & kWorldMask; }
constexpr uint8_t material_of(uint64_t w) { return static_cast<uint8_t>(w); }

int64_t steady_ns() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::atomic<uint64_t> g_words[kSlots];  // the table the link reads
std::atomic<uint32_t> g_count{0};       // words in use
std::atomic<uint64_t> g_applied{0};

std::mutex g_mu;            // members: the table's changes, owners, the install state
KilnOwner g_owners[kSlots]; // under g_mu: the owner of each word in use
KilnOwner g_retired[kRetiredKept];  // under g_mu: revoked owners, a ring
uint32_t g_retired_next = 0;

bool retired_locked(KilnOwner owner) {
    for (KilnOwner o : g_retired)
        if (o == owner) return true;
    return false;
}

// the install state (under g_mu, read lock-free by usable())
std::atomic<int64_t (*)()> g_clock{&steady_ns};
std::atomic<Installer> g_installer{nullptr};
std::atomic<bool> g_bound{false}, g_failed{false};
std::atomic<const char*> g_why{nullptr};
std::atomic<uint64_t> g_generation{1};
uint32_t g_attempts = 0;
int64_t g_last_attempt_ns = 0;

void bump() { g_generation.fetch_add(1, std::memory_order_acq_rel); }

void drop_locked(uint32_t i) {
    g_words[i].store(0, std::memory_order_release);
    g_owners[i] = 0;
    g_count.fetch_sub(1, std::memory_order_acq_rel);
}

enum class Ready { Bound, Pending, Failed };

// Under g_mu: the link in, or why not.
Ready ready_locked() {
    if (g_bound.load(std::memory_order_acquire)) return Ready::Bound;
    const Installer fn = g_installer.load(std::memory_order_acquire);
    if (!fn) return Ready::Failed;
    const int64_t now = g_clock.load(std::memory_order_relaxed)();
    if (g_attempts && now - g_last_attempt_ns < kInstallRetryNs) return Ready::Pending;
    g_last_attempt_ns = now;
    const uint32_t attempt = ++g_attempts;
    const char* why = nullptr;
    const Install result = fn(&why);
    if (result == Install::Bound) {
        g_bound.store(true, std::memory_order_release);
        g_installer.store(nullptr, std::memory_order_release);
        bump();
        return Ready::Bound;
    }
    if (result == Install::Again && attempt < kInstallAttempts) {
        if (why) g_why.store(why, std::memory_order_release);
        return Ready::Pending;
    }
    g_why.store(why ? why : kInstallFailed, std::memory_order_release);
    g_installer.store(nullptr, std::memory_order_release);
    g_failed.store(true, std::memory_order_release);
    bump();
    return Ready::Failed;
}

}  // namespace

KilnResult set(const Env& env, KilnOwner owner, KilnEntity player, uint32_t material) {
    if (!owner || !player || !material || material > 0xffu) return KILN_ERR_INVALID_ARGUMENT;
    std::lock_guard lock(g_mu);
    if (retired_locked(owner)) return KILN_ERR_REVOKED;
    if (!usable(nullptr, nullptr)) return KILN_ERR_UNAVAILABLE;
    if (!env.live_world) return KILN_GAMEPLAY_HAMMER_ERR_NO_WORLD;
    if (ready_locked() != Ready::Bound) return KILN_ERR_UNAVAILABLE;
    const uint64_t word = pack(player, env.live_world, material);
    uint32_t free = kSlots;
    for (uint32_t i = 0; i < kSlots; ++i) {
        const uint64_t w = g_words[i].load(std::memory_order_relaxed);
        if (w && player_of(w) == player) {  // a newer set replaces it, whoever set it (or an older world's entry)
            g_words[i].store(word, std::memory_order_release);
            g_owners[i] = owner;
            return KILN_OK;
        }
        if (!w && free == kSlots) free = i;
    }
    if (free == kSlots) return KILN_ERR_BUFFER_TOO_SMALL;
    g_owners[free] = owner;
    g_count.fetch_add(1, std::memory_order_acq_rel);
    g_words[free].store(word, std::memory_order_release);
    return KILN_OK;
}

KilnResult clear(KilnOwner owner, KilnEntity player) {
    if (!owner) return KILN_ERR_INVALID_ARGUMENT;
    std::lock_guard lock(g_mu);
    bool found = false;
    for (uint32_t i = 0; i < kSlots; ++i) {
        const uint64_t w = g_words[i].load(std::memory_order_relaxed);
        if (!w || g_owners[i] != owner || (player && player_of(w) != player)) continue;
        drop_locked(i);
        found = true;
    }
    return found || !player ? KILN_OK : KILN_ERR_NOT_FOUND;
}

KilnResult get(KilnEntity player, uint32_t* out_material, KilnOwner* out_owner) {
    if (!player) return KILN_ERR_INVALID_ARGUMENT;
    std::lock_guard lock(g_mu);
    for (uint32_t i = 0; i < kSlots; ++i) {
        const uint64_t w = g_words[i].load(std::memory_order_relaxed);
        if (!w || player_of(w) != player) continue;
        if (out_material) *out_material = material_of(w);
        if (out_owner) *out_owner = g_owners[i];
        return KILN_OK;
    }
    return KILN_ERR_NOT_FOUND;
}

KilnResult status(KilnGameplayHammerStatus* out) {
    if (!out || out->size < sizeof(KilnGameplayHammerStatus)) return KILN_ERR_INVALID_ARGUMENT;
    const uint32_t size = out->size;
    *out = KilnGameplayHammerStatus{};
    out->size = size;
    out->players = g_count.load(std::memory_order_acquire);
    out->installed = g_bound.load(std::memory_order_acquire) ? 1u : 0u;
    out->applied = g_applied.load(std::memory_order_relaxed);
    return KILN_OK;
}

bool any() { return g_count.load(std::memory_order_acquire) != 0; }

bool substitute(uint32_t world, KilnEntity player, uint8_t* out) {
    if (!world || !player || !any()) return false;
    for (uint32_t i = 0; i < kSlots; ++i) {
        const uint64_t w = g_words[i].load(std::memory_order_acquire);
        if (!w || player_of(w) != player || world_of(w) != (world & kWorldMask)) continue;
        *out = material_of(w);
        g_applied.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    return false;
}

void world_stopped() {
    // one server world at a time: the next one starts after this STOPPING, so every entry is of this world or older
    std::lock_guard lock(g_mu);
    for (uint32_t i = 0; i < kSlots; ++i)
        if (g_words[i].load(std::memory_order_relaxed)) drop_locked(i);
}

void player_left(KilnEntity player) {
    if (!player) return;
    std::lock_guard lock(g_mu);
    for (uint32_t i = 0; i < kSlots; ++i) {
        const uint64_t w = g_words[i].load(std::memory_order_relaxed);
        if (w && player_of(w) == player) drop_locked(i);
    }
}

void owner_gone(KilnOwner owner) {
    if (!owner) return;
    std::lock_guard lock(g_mu);
    for (uint32_t i = 0; i < kSlots; ++i)
        if (g_words[i].load(std::memory_order_relaxed) && g_owners[i] == owner) drop_locked(i);
    if (!retired_locked(owner)) {
        g_retired[g_retired_next] = owner;
        g_retired_next = (g_retired_next + 1) % kRetiredKept;
    }
}

void set_installer(Installer install) {
    std::lock_guard lock(g_mu);
    g_installer.store(install, std::memory_order_release);
    if (install) {
        g_failed.store(false, std::memory_order_release);
        g_attempts = 0;
    }
    bump();
}

void unbound_reason(const char* why) {
    g_why.store(why, std::memory_order_release);
    bump();
}

bool usable(const char** why, bool* installed) {
    const bool bound = g_bound.load(std::memory_order_acquire);
    if (installed) *installed = bound;
    if (bound || (!g_failed.load(std::memory_order_acquire) && g_installer.load(std::memory_order_acquire))) return true;
    if (why) {
        const char* w = g_why.load(std::memory_order_acquire);
        *why = w ? w : kUnbound;
    }
    return false;
}

bool install_failed() { return g_failed.load(std::memory_order_acquire); }
uint64_t generation() { return g_generation.load(std::memory_order_acquire); }

void set_clock_for_tests(int64_t (*ns)()) { g_clock.store(ns ? ns : &steady_ns); }

void reset_for_tests() {
    std::lock_guard lock(g_mu);
    for (uint32_t i = 0; i < kSlots; ++i) {
        g_words[i].store(0);
        g_owners[i] = 0;
    }
    for (KilnOwner& o : g_retired) o = 0;
    g_retired_next = 0;
    g_count.store(0);
    g_applied.store(0);
    g_installer.store(nullptr);
    g_bound.store(false);
    g_failed.store(false);
    g_why.store(nullptr);
    g_attempts = 0;
    g_last_attempt_ns = 0;
    bump();
}

}  // namespace kg::hammer
