// SPDX-License-Identifier: MIT
// gate: binder assets (an override put with KILN_ASSET_PUT_GAME_LAYOUT follows the game's copy: guarded reads of the game's resident bytes, stores into Kiln's own served copy)
// kiln.assets: an override that keeps the game's layout follows the game's own copy (kiln_assets.h KILN_ASSET_PUT_GAME_LAYOUT,
// 0.2.0-dev.32.14).
//
// The trap it closes (nyss-points, 32.11): once Kiln serves an override of a game resource, the game reads Kiln's copy (the
// ResourceData hook, hooks.cpp), but a writer that finds the resource through the resource service's own index (hosted
// ShroudForge's guarded write, an installed native mod) changes the game's copy, which nobody reads any more. Kiln's own
// layers (kiln.content's registry fields, kiln.knowledge's auto layer, ...) copy the bytes beneath them, change values in place
// and append what moves or is new past the game copy's size: every byte below that size that no layer changed still means
// what the same byte of the game's copy means. So such a byte can follow the game's copy.
//
// Per carried key, in 8-byte words from the resource's start, below span = min(game copy's size, served copy's size):
// - claimed: a Kiln layer changed the word (the served copy differs there from the bytes it was composed over: the game's copy
//   for the first layer, the copy served before it for each later one). Restoring an older copy restores its claims. A claimed word keeps Kiln's value:
//   a Kiln layer's explicit edit wins over another writer (docs/kiln/services/assets.md).
// - seen: the game's copy as last read. Every pass (a thread, every 250 ms; carry_now for a reader about to use a range) reads
//   the game's copy (the game's ResourceData before and after a guarded copy: a copy that moved or cannot be read carries
//   nothing) and stores, for each unclaimed word whose bytes changed since `seen`, those bytes into the served copy (one
//   aligned 8-byte store: a reader sees the old word or the new one).
// - a moved game copy (the game loaded it again), another handle or another size ends carrying; partial trailing words are not carried.
// - an item of the key put without the flag ends carrying for the key for the process (logged): its bytes need not keep the
//   game's layout.
// Lock order: store.cpp's g_mu, then g_carry_mu. No game call is made under g_carry_mu.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include "assets.h"

namespace ka {
namespace {

constexpr size_t kWord = 8;
constexpr size_t kMaxSpan = size_t{64} << 20;  // a larger game copy is not carried (the pass copies it)
constexpr unsigned kLoggedPasses = 8;          // carrying passes of a key logged at info level, later ones at debug level
constexpr unsigned kLoggedKept = 16;           // kept words of a key logged one by one, later ones only counted

struct Carry {
    uint32_t handle = 0;
    uint8_t* served = nullptr;  // keep_alloc'd (never freed, writable): the served copy now
    size_t served_size = 0;
    uint64_t registration = 0;
    uint64_t revision = 0;  // invalidates a read in flight across another merge, publication, or removal/re-serve
    std::unordered_map<const uint8_t*, std::vector<uint8_t>> saved_claims;  // claims of a previously served layer
    const uint8_t* game = nullptr;  // the game's copy the base was read from; nullptr: no base yet
    size_t game_size = 0;
    size_t span = 0;                // min(game_size, served_size) once there is a base
    std::vector<uint8_t> seen;      // span bytes: the game's copy as last read
    std::vector<uint8_t> claimed;   // per word: a Kiln layer changed it
    std::vector<uint8_t> reported;  // per word: its kept change is in kiln.log (or counted past kLoggedKept)
    uint64_t carried = 0, kept = 0, passes = 0, moved = 0;
    unsigned logged_passes = 0, logged_kept = 0;
};

std::mutex g_carry_mu;
uint64_t g_revision = 0;  // process-wide: a removed key cannot reuse the revision of an in-flight read
std::unordered_map<Key, Carry, KeyHash> g_carry;
std::unordered_map<const uint8_t*, Key> g_by_served;    // served copy -> key (carry_now)
std::unordered_map<Key, std::string, KeyHash> g_carry_off;  // keys whose carrying ended, for the process: why

size_t words_of(size_t n) { return (n + kWord - 1) / kWord; }

uint64_t load_word(const uint8_t* p, size_t n) {  // n bytes (1..8) at p; whole aligned words in one load
    uint64_t v = 0;
    if (n == kWord) return std::atomic_ref<uint64_t>(*reinterpret_cast<uint64_t*>(const_cast<uint8_t*>(p))).load(std::memory_order_relaxed);
    std::memcpy(&v, p, n);
    return v;
}
void store_word(uint8_t* p, size_t n, uint64_t v) {  // a reader sees the old word or the new one
    if (n == kWord) return std::atomic_ref<uint64_t>(*reinterpret_cast<uint64_t*>(p)).store(v, std::memory_order_release);
    std::memcpy(p, &v, n);
}
uint64_t load_scalar(const uint8_t* p, uint32_t width) {
    switch (width) {
        case 1: return std::atomic_ref<uint8_t>(*const_cast<uint8_t*>(p)).load(std::memory_order_relaxed);
        case 2: return std::atomic_ref<uint16_t>(*reinterpret_cast<uint16_t*>(const_cast<uint8_t*>(p))).load(std::memory_order_relaxed);
        case 4: return std::atomic_ref<uint32_t>(*reinterpret_cast<uint32_t*>(const_cast<uint8_t*>(p))).load(std::memory_order_relaxed);
        default: return std::atomic_ref<uint64_t>(*reinterpret_cast<uint64_t*>(const_cast<uint8_t*>(p))).load(std::memory_order_relaxed);
    }
}
void store_scalar(uint8_t* p, uint32_t width, uint64_t v) {
    switch (width) {
        case 1: return std::atomic_ref<uint8_t>(*p).store(static_cast<uint8_t>(v), std::memory_order_release);
        case 2: return std::atomic_ref<uint16_t>(*reinterpret_cast<uint16_t*>(p)).store(static_cast<uint16_t>(v), std::memory_order_release);
        case 4: return std::atomic_ref<uint32_t>(*reinterpret_cast<uint32_t*>(p)).store(static_cast<uint32_t>(v), std::memory_order_release);
        default: return std::atomic_ref<uint64_t>(*reinterpret_cast<uint64_t*>(p)).store(v, std::memory_order_release);
    }
}

std::string json_esc(const std::string& s) {
    std::string o;
    for (const char ch : s) {
        const unsigned char c = static_cast<unsigned char>(ch);
        if (c == '"' || c == '\\') o += '\\', o += ch;
        else if (c < 0x20) {
            char b[8];
            std::snprintf(b, sizeof b, "\\u%04x", c);
            o += b;
        } else o += ch;
    }
    return o;
}

// The game's copy of `handle` now: its place and size, and (when `out`) bytes [lo, hi) of it, read between two lookups that
// agree. False: no copy, a copy that cannot be read, or one that moved meanwhile.
bool read_game(uint32_t handle, size_t lo, size_t hi, uint8_t* out, DataSpan* where) {
    const uintptr_t S = g_S.load();
    DataSpan a{}, b{};
    if (!S || !game_data(S, handle, &a) || !a.data) return false;
    if (out) {
        if (hi > a.size || lo > hi) return false;
        if (hi > lo && !game_copy(out, a.data + lo, hi - lo)) return false;
        if (!game_data(S, handle, &b) || b.data != a.data || b.size != a.size) return false;
    }
    *where = a;
    return true;
}

// The base of a key from a copy of the whole game copy (under g_carry_mu): the words the served copy changed from it are Kiln's.
void set_base_locked(Carry& c, const DataSpan& at, std::vector<uint8_t>&& whole) {
    c.game = at.data;
    c.game_size = static_cast<size_t>(at.size);
    // Never publish a partial word with memcpy: another thread may read that tail as one scalar.
    c.span = std::min(c.game_size, c.served_size) / kWord * kWord;
    c.revision = ++g_revision;
    whole.resize(c.span);
    c.seen = std::move(whole);
    c.claimed.assign(words_of(c.span), 0);
    c.reported.assign(c.claimed.size(), 0);
    for (size_t w = 0; w < c.claimed.size(); ++w) {
        const size_t a = w * kWord, n = std::min(kWord, c.span - a);
        if (std::memcmp(c.served + a, c.seen.data() + a, n) != 0) c.claimed[w] = 1;
    }
}

void stop_locked(const Key& k, const std::string& why, bool was_carried) {
    if (const auto it = g_carry.find(k); it != g_carry.end()) {
        g_by_served.erase(it->second.served);
        g_carry.erase(it);
    }
    if (!g_carry_off.emplace(k, why).second) return;
    if (was_carried)
        LOGW("assets: resource %s is no longer kept in step with the game's copy: %s; writes of other mods to the game's copy no "
             "longer reach the copy the game reads",
             key_str(k).c_str(), why.c_str());
    else
        LOGW("assets: resource %s is not kept in step with the game's copy: %s", key_str(k).c_str(), why.c_str());
}

struct Line {
    int level;
    std::string text;
};
void flush_lines(const std::vector<Line>& lines) {
    for (const Line& l : lines) logf(l.level, "%s", l.text.c_str());
}
std::string based_line(const Key& k, const Carry& c) {
    return "assets: resource " + key_str(k) + ": kept in step with the game's copy (KILN_ASSET_PUT_GAME_LAYOUT; " + std::to_string(c.span) +
           " bytes, " + std::to_string(std::count(c.claimed.begin(), c.claimed.end(), 1)) + " word(s) set by Kiln's layers)";
}

// One pass over [lo, hi) of a key's span (word-aligned, under g_carry_mu): `now` holds the game's bytes [lo, hi) of the copy
// the base was read from. Returns the words carried.
size_t merge_locked(const Key& k, Carry& c, size_t lo, size_t hi, const uint8_t* now, std::vector<Line>* lines) {
    ++c.passes;
    size_t carried = 0;
    for (size_t a = lo; a < hi; a += kWord) {
        const size_t w = a / kWord, n = std::min(kWord, hi - a);
        const uint8_t* g = now + (a - lo);
        uint8_t* s = c.seen.data() + a;
        if (std::memcmp(g, s, n) == 0) continue;
        if (c.claimed[w]) {
            std::memcpy(s, g, n);
            ++c.kept;
            if (!c.reported[w]) {
                c.reported[w] = 1;
                if (c.logged_kept++ < kLoggedKept) {
                    char line[384];
                    std::snprintf(line, sizeof line,
                                  "assets: resource %s +0x%zx: another writer changed a word of the game's copy that a Kiln layer set; "
                                  "the copy the game reads keeps Kiln's value (a Kiln edit wins; logged once per word%s)",
                                  key_str(k).c_str(), a, c.logged_kept == kLoggedKept ? "; later words are only counted in status" : "");
                    lines->push_back({KILN_LOG_INFO, line});
                }
            }
            continue;
        }
        // the bytes that changed take the game's value; the others keep the served copy's (a loaded write of Kiln's interpreter)
        const size_t m = std::min(kWord, c.served_size - a);
        uint64_t v = load_word(c.served + a, m);
        for (size_t i = 0; i < n; ++i)
            if (g[i] != s[i]) reinterpret_cast<uint8_t*>(&v)[i] = g[i];
        store_word(c.served + a, m, v);
        std::memcpy(s, g, n);
        ++carried;
    }
    if (carried) {
        c.carried += carried;
        const bool info = c.logged_passes < kLoggedPasses;
        char line[384];
        std::snprintf(line, sizeof line,
                      "assets: resource %s: carried %zu word(s) another writer changed in the game's copy into the copy the game reads "
                      "(KILN_ASSET_PUT_GAME_LAYOUT; %llu in all%s)",
                      key_str(k).c_str(), carried, static_cast<unsigned long long>(c.carried),
                      c.logged_passes + 1 == kLoggedPasses ? "; later passes are logged at debug level" : "");
        ++c.logged_passes;
        lines->push_back({info ? KILN_LOG_INFO : KILN_LOG_DEBUG, line});
    }
    return carried;
}

// One key: the game's copy read (outside the lock), then merged. whole: a pass (the whole span; a key with no base takes it
// from this read; a moved copy stops carrying); else carry_now's [lo, hi), which only carries.
size_t carry_key(const Key& k, uint32_t handle, size_t lo, size_t hi, bool whole) {
    DataSpan at{};
    if (!read_game(handle, 0, 0, nullptr, &at)) return 0;
    const size_t game_size = static_cast<size_t>(at.size);
    uint64_t revision = 0;
    {
        std::lock_guard lock(g_carry_mu);
        const auto it = g_carry.find(k);
        if (it == g_carry.end() || it->second.handle != handle) return 0;
        const Carry& c = it->second;
        if (c.game && game_size != c.game_size) {
            stop_locked(k, "the game's copy changed its size (" + std::to_string(c.game_size) + " -> " + std::to_string(game_size) + " bytes)", true);
            return 0;
        }
        if (!c.game && game_size > kMaxSpan) {
            stop_locked(k, "the game's copy is over 64 MiB (" + std::to_string(game_size) + " bytes)", true);
            return 0;
        }
        if (c.game && at.data != c.game) {
            stop_locked(k, "the game's copy moved (loaded again)", true);
            return 0;
        }
        if (!whole && !c.game) return 0;  // the pass takes the base
        revision = c.revision;
        const size_t limit = c.game ? c.span : std::min(game_size, c.served_size) / kWord * kWord;
        if (whole) lo = 0, hi = limit;
        lo = std::min(limit, lo / kWord * kWord);
        hi = hi >= limit ? limit : std::min(limit, (hi + kWord - 1) / kWord * kWord);
    }
    if (hi <= lo) return 0;
    uint8_t small[4096];
    std::vector<uint8_t> big;
    uint8_t* buf = small;
    if (hi - lo > sizeof small) big.resize(hi - lo), buf = big.data();
    DataSpan read{};
    if (!read_game(handle, lo, hi, buf, &read)) return 0;
    std::vector<Line> lines;
    size_t carried = 0;
    {
        std::lock_guard lock(g_carry_mu);
        const auto it = g_carry.find(k);
        if (it == g_carry.end() || it->second.handle != handle) return 0;
        Carry& c = it->second;
        // Game reads are outside this lock. Never merge a snapshot sampled before a newer scan or into a different copy.
        if (c.revision != revision) return 0;
        if (read.data != at.data || read.size != at.size) return 0;
        const bool all = lo == 0 && hi == (c.game ? c.span : std::min(static_cast<size_t>(read.size), c.served_size) / kWord * kWord);
        if (!c.game) {
            if (!whole || !all) return 0;
            set_base_locked(c, read, big.empty() ? std::vector<uint8_t>(buf, buf + hi) : std::move(big));
            lines.push_back({KILN_LOG_INFO, based_line(k, c)});
        } else if (static_cast<size_t>(read.size) != c.game_size) {
            stop_locked(k, "the game's copy changed its size (" + std::to_string(c.game_size) + " -> " + std::to_string(read.size) + " bytes)", true);
        } else if (read.data != c.game) {
            stop_locked(k, "the game's copy moved (loaded again)", true);
        } else {
            carried = merge_locked(k, c, lo, hi, buf, &lines);
            c.revision = ++g_revision;
        }
    }
    flush_lines(lines);
    return carried;
}

#ifndef KILN_ASSETS_CATALOG_TEST
std::atomic<bool> g_poller{false};
void start_poller() {
    if (g_poller.exchange(true)) return;
    try {
        std::thread([] {
            for (;;) {
                std::this_thread::sleep_for(std::chrono::milliseconds(250));
                try {
                    carry_poll();
                } catch (...) {
                }
            }
        }).detach();
    } catch (...) {
        g_poller.store(false);
        LOGW("assets: no thread to keep served copies in step with the game's copies: they follow only when read (carry_now)");
    }
}
#else
void start_poller() {}
#endif

}  // namespace

void carry_served_locked(const Key& key, uint32_t handle, const uint8_t* served, size_t size, uint64_t registration, const char* off_why) {
    bool tracked = false;
    {
        std::lock_guard lock(g_carry_mu);
        if (g_carry_off.count(key)) return;
        const auto it = g_carry.find(key);
        tracked = it != g_carry.end();
        if (off_why) return stop_locked(key, off_why, tracked);
        if (tracked && it->second.served == served && it->second.handle == handle) return;  // the same copy: nothing new
    }
    // a key with no base: the game's copy now (a game call: before g_carry_mu)
    DataSpan at{};
    std::vector<uint8_t> base;
    if (!tracked && read_game(handle, 0, 0, nullptr, &at)) {
        if (at.size > kMaxSpan) {
            std::lock_guard lock(g_carry_mu);
            stop_locked(key, "the game's copy is over 64 MiB (" + std::to_string(at.size) + " bytes)", false);
            return;
        }
        const size_t n = std::min(static_cast<size_t>(at.size), size) / kWord * kWord;
        const DataSpan before = at;
        base.resize(n);
        if (!read_game(handle, 0, n, base.data(), &at) || at.data != before.data || at.size != before.size)
            base.clear(), at = DataSpan{};
    }
    std::vector<Line> lines;
    {
        std::lock_guard lock(g_carry_mu);
        if (g_carry_off.count(key)) return;
        auto [it, fresh] = g_carry.try_emplace(key);
        Carry& c = it->second;
        uint8_t* now = const_cast<uint8_t*>(served);  // keep_alloc'd and never freed: Kiln's own memory
        if (fresh || !c.game) {
            if (!fresh) g_by_served.erase(c.served);
            c.handle = handle;
            c.served = now;
            c.served_size = size;
            c.registration = registration;
            c.revision = ++g_revision;
            g_by_served[now] = key;
            if (at.data && base.size() == std::min(static_cast<size_t>(at.size), size) / kWord * kWord) {
                set_base_locked(c, at, std::move(base));
                lines.push_back({KILN_LOG_INFO, based_line(key, c)});
            }
            start_poller();
        } else if (c.handle != handle) {
            stop_locked(key, "the game's resource handle changed", true);
        } else {
            const uint8_t* old = c.served;
            const size_t old_size = c.served_size;
            const size_t span = std::min(c.game_size, size) / kWord * kWord;
            c.saved_claims[old] = c.claimed;
            const auto saved = c.saved_claims.find(now);
            const bool restored = saved != c.saved_claims.end();
            if (restored) c.claimed = saved->second;
            const bool newer = !restored && registration > c.registration;
            c.claimed.resize(words_of(span), 0);
            c.reported.resize(c.claimed.size(), 0);
            c.seen.resize(span, 0);
            size_t claimed = 0, synced = 0;
            for (size_t w = 0; w < c.claimed.size(); ++w) {
                const size_t a = w * kWord, n = std::min(kWord, span - a);
                if (newer) {
                    // a later layer, composed over the copy served before it: what it changed is Kiln's
                    const bool differs = a + n > std::min(old_size, c.span) || std::memcmp(now + a, old + a, n) != 0;
                    if (a + n <= c.span && std::memcmp(now + a, c.seen.data() + a, n) == 0) c.claimed[w] = 0;
                    else if (differs && !c.claimed[w]) c.claimed[w] = 1, ++claimed;
                } else if (!c.claimed[w] && a + n <= c.span && std::memcmp(now + a, c.seen.data() + a, n) != 0) {
                    // an older item served again (the newer one was taken off): its unclaimed words from the game's copy
                    uint64_t v = 0;
                    std::memcpy(&v, c.seen.data() + a, n);
                    store_word(now + a, std::min(kWord, size - a), (load_word(now + a, std::min(kWord, size - a)) & ~(n == kWord ? ~0ull : ((1ull << (8 * n)) - 1))) | v);
                    ++synced;
                }
            }
            g_by_served.erase(old);
            c.served = now;
            c.served_size = size;
            c.registration = std::max(c.registration, registration);
            c.revision = ++g_revision;
            c.span = span;
            g_by_served[now] = key;
            if (claimed || synced)
                lines.push_back({KILN_LOG_INFO, "assets: resource " + key_str(key) + ": " +
                                                    (newer ? std::to_string(claimed) + " more word(s) set by a later Kiln layer"
                                                           : std::to_string(synced) + " word(s) of the copy served again brought in step with the game's copy")});
        }
    }
    flush_lines(lines);
}

void carry_forget_locked(const Key& key) {
    std::lock_guard lock(g_carry_mu);
    const auto it = g_carry.find(key);
    if (it == g_carry.end()) return;
    g_by_served.erase(it->second.served);
    g_carry.erase(it);
    LOGD("assets: resource %s is not served as an override any more: not kept in step with the game's copy", key_str(key).c_str());
}

bool carry_tracked(const Key& key) {
    std::lock_guard lock(g_carry_mu);
    return g_carry.count(key) != 0;
}

std::vector<Key> carry_keys() {
    std::lock_guard lock(g_carry_mu);
    std::vector<Key> out;
    out.reserve(g_carry.size());
    for (const auto& [k, c] : g_carry) out.push_back(k);
    return out;
}

size_t carry_poll() {
    std::vector<std::pair<Key, uint32_t>> keys;
    {
        std::lock_guard lock(g_carry_mu);
        keys.reserve(g_carry.size());
        for (const auto& [k, c] : g_carry) keys.emplace_back(k, c.handle);
    }
    size_t carried = 0;
    for (const auto& [k, h] : keys) carried += carry_key(k, h, 0, SIZE_MAX, true);
    return carried;
}

uint32_t carry_now(const void* data, size_t offset, size_t length) {
    if (!data) return 0;
    Key k{};
    uint32_t handle = 0;
    {
        std::lock_guard lock(g_carry_mu);
        const auto at = g_by_served.find(static_cast<const uint8_t*>(data));
        if (at == g_by_served.end()) return 0;
        k = at->second;
        handle = g_carry.at(k).handle;
    }
    if (length && offset <= SIZE_MAX - length) carry_key(k, handle, offset, offset + length, false);
    return 1;
}

CarryWrite carry_exchange(const Key& key, const void* expected_full, size_t size, size_t offset, uint32_t width, uint64_t expected,
                          uint64_t desired, uint64_t* observed) {
    std::lock_guard lock(g_carry_mu);
    const auto it = g_carry.find(key);
    if (it == g_carry.end() || !it->second.game) return CarryWrite::not_carried;
    Carry& c = it->second;
    if (!(width == 1 || width == 2 || width == 4 || width == 8) || offset % width || offset > c.span || width > c.span - offset)
        return CarryWrite::outside;
    for (size_t w = offset / kWord; w <= (offset + width - 1) / kWord; ++w)
        if (c.claimed[w]) return CarryWrite::kiln_word;
    uint8_t* p = c.served + offset;
    const uint64_t now = load_scalar(p, width);
    if (observed) *observed = now;
    if (size != c.served_size || std::memcmp(expected_full, c.served, size) != 0 || now != expected) return CarryWrite::conflict;
    store_scalar(p, width, desired);
    c.revision = ++g_revision;
    return CarryWrite::written;
}

std::string carry_status_json() {
    std::lock_guard lock(g_carry_mu);
    std::string out = "\"carried\":[";
    bool first = true;
    for (const auto& [k, c] : g_carry) {
        char b[384];
        std::snprintf(b, sizeof b,
                      "%s{\"key\":\"%s\",\"based\":%s,\"bytes\":%zu,\"kilnWords\":%zu,\"carried\":%llu,\"kept\":%llu,\"passes\":%llu,\"moved\":%llu}",
                      first ? "" : ",", key_str(k).c_str(), c.game ? "true" : "false", c.span,
                      static_cast<size_t>(std::count(c.claimed.begin(), c.claimed.end(), 1)), static_cast<unsigned long long>(c.carried),
                      static_cast<unsigned long long>(c.kept), static_cast<unsigned long long>(c.passes),
                      static_cast<unsigned long long>(c.moved));
        out += b;
        first = false;
    }
    out += "],\"carriedOff\":[";
    first = true;
    for (const auto& [k, why] : g_carry_off) {
        out += std::string(first ? "" : ",") + "{\"key\":\"" + key_str(k) + "\",\"why\":\"" + json_esc(why) + "\"}";
        first = false;
    }
    return out + "]";
}

}  // namespace ka
