// SPDX-License-Identifier: MIT
// gate: binder assets (an override put with KILN_ASSET_PUT_GAME_LAYOUT follows the game's copy: guarded reads of the game's resident bytes, stores into Kiln's own served copy)
// kiln.assets: an override that keeps the game's layout follows the game's own copy (kiln_assets.h KILN_ASSET_PUT_GAME_LAYOUT,
// 0.2.0-dev.32.14).
//
// The trap it closes (nyss-points, 32.11): once Kiln serves an override of a game resource, the game reads Kiln's copy (the
// ResourceData hook, hooks.cpp), but a writer that finds the resource through the resource service's own index (hosted
// ShroudForge's guarded write, an installed native mod) changes the game's copy, which nobody reads any more. Kiln's own
// layers (kiln.content's registry fields, kiln.knowledge's auto layer, ...) copy the bytes beneath them, change values in place
// and append what moves or is new past the game copy's size: a value below that size that no layer changed still means what
// the same value of the game's copy means. So such a value can follow the game's copy.
//
// What is carried: numeric scalars, nothing else. Per carried key a byte map from the resource's type (kiln.types, the key's
// type hash): the root struct's fields, static arrays, and blob arrays, optionals and variants followed through each copy's own
// headers. A byte is carried when it is a numeric scalar (bool, integer, float, enum, flag set) at the same place in the served
// copy and in the game's copy. Blob headers (offsets, counts), strings, GUIDs, references, padding, and bytes only one of the
// copies reaches (a table a layer moved past the end leaves its old place unread) are never carried. A blob header of the
// game's copy that changes ends carrying for the key (its layout is not the one mapped). Without kiln.types for the type, only
// the ranges a Kiln service declared scalar are carried (carry_scalars: kiln.players declares the knowledge rewards' amounts).
//
// Per carried key, in 8-byte words below span = min(game copy's size, served copy's size) rounded down to a word:
// - claimed: a Kiln layer changed the word. A claimed word keeps Kiln's value: a Kiln layer's explicit edit wins over another
//   writer (docs/kiln/services/assets.md). The first serve claims what differs from the game's copy. A later put claims what
//   its layer changed from the copy that layer read (below); an edit back to the game's value releases the claim. Taking the
//   later copy off restores the claims of the copy served again.
// - seen: the game's copy as last read. A pass (a thread, every 250 ms; carry_now for a reader about to use a range) reads the
//   game's copy (the game's ResourceData before and after a guarded copy: a copy that moved or cannot be read carries nothing)
//   and stores, for each unclaimed word whose scalar bytes changed since `seen`, those bytes into the served copy (one aligned
//   8-byte store: a reader sees the old word or the new one).
// - a moved game copy (the game loaded it again), another handle or another size ends carrying.
// - an item of the key put without the flag ends carrying for the key for the process (logged).
//
// Who composed what (a carry between a layer's read and its put): resource_data / resource_read of a carried copy opens a read
// for the calling thread (store.cpp carry_note_read): the read's revision, the copy it read. Every later store into a served
// copy that a read is open on is journaled (word, old value, revision). A put of the key from that thread is compared word by
// word with what that read could have seen: the copy then (its bytes now, and the old values the journal holds since). A word
// equal to it is the layer's unedited word: it claims nothing, keeps the claim it had, and takes the value served now (what
// a carry put there since). Only words the layer changed are claimed. A put with no read open on its thread (a layer composing
// from a copy it kept, or reading on another thread) is compared with the copy served at the put.
//
// Lifetime: every game read is under a lease. A stopping server or client world, and the process's exit, park carrying: the
// park waits for the leases in flight (at most 250 ms) and no new one is given until a world starts again (assets.cpp
// subscribes; without world events, a lease needs a world running, asked of the core before each one). A scalar write into a
// served copy (carry_exchange) re-checks the caller's session after it took the lock.
//
// Cost: at most 4 MiB of scalar bytes per resource and 8 MiB over all of them (a resource past either is not carried, logged);
// a pass reads at most 1 MiB of the game's copies, in chunks of at most 64 KiB, round robin over the keys; the lock is held for
// one chunk's merge at a time, so carry_now (one range, its own chunks) never waits behind a whole pass.
// Lock order: store.cpp's g_mu, then g_carry_mu; g_life_mu is a leaf. No game call is made under g_carry_mu.
#include <algorithm>
#include <atomic>
#include <bit>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

#include "assets.h"
#include "services/kiln_types.h"

namespace ka {
namespace {

constexpr size_t kWord = 8;
constexpr size_t kMaxSpan = size_t{64} << 20;         // a larger game copy is not carried (its base is a copy of it)
constexpr size_t kMaxKeyScalar = size_t{4} << 20;     // scalar bytes one resource may carry
constexpr size_t kMaxTotalScalar = size_t{8} << 20;   // scalar bytes all carried resources may carry together
constexpr size_t kChunk = size_t{64} << 10;           // one guarded read and one hold of the carry lock
constexpr size_t kScanBudget = size_t{1} << 20;       // bytes of the game's copies one pass reads
constexpr size_t kMaxReads = 64;                      // open reads (the oldest is closed first)
constexpr size_t kMaxJournal = size_t{1} << 16;       // journaled stores per served copy while reads are open on it
constexpr size_t kMaxNodes = size_t{4} << 20;         // nodes of one type walk
constexpr unsigned kMaxDepth = 64;
constexpr unsigned kLoggedPasses = 8;  // carrying passes of a key logged at info level, later ones at debug level
constexpr unsigned kLoggedKept = 16;   // kept words of a key logged one by one, later ones only counted
constexpr auto kParkWait = std::chrono::milliseconds(250);

size_t words_of(size_t n) { return (n + kWord - 1) / kWord; }
size_t chunks_of(size_t n) { return (n + kChunk - 1) / kChunk; }

uint64_t load_word(const uint8_t* p) {  // an aligned word in one load (served copies are 16-aligned, spans whole words)
    return std::atomic_ref<uint64_t>(*reinterpret_cast<uint64_t*>(const_cast<uint8_t*>(p))).load(std::memory_order_relaxed);
}
void store_word(uint8_t* p, uint64_t v) {  // a reader sees the old word or the new one
    std::atomic_ref<uint64_t>(*reinterpret_cast<uint64_t*>(p)).store(v, std::memory_order_release);
}
uint64_t plain_word(const uint8_t* p) {  // a word of Kiln's own copy no other thread stores into
    uint64_t v = 0;
    std::memcpy(&v, p, kWord);
    return v;
}
uint64_t byte_mask(uint8_t bits) {  // bit i of `bits` -> byte i of the word
    uint64_t m = 0;
    for (unsigned i = 0; i < kWord; ++i)
        if (bits & (1u << i)) m |= uint64_t{0xff} << (8 * i);
    return m;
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
std::string hex(size_t v) {
    char b[24];
    std::snprintf(b, sizeof b, "0x%zx", v);
    return b;
}

// ---- lifetime ----------------------------------------------------------------------------------------------------------
enum : int { kGateNone = 0, kGateEvents = 1, kGateSession = 2 };
std::mutex g_life_mu;               // a leaf: nothing is taken under it
std::condition_variable g_life_cv;  // the leases in flight went to zero
std::condition_variable g_poll_cv;  // the thread's sleep (ended at exit)
unsigned g_leases = 0;
bool g_parked = false, g_exit = false;
std::atomic<bool> g_parked_now{false};
std::atomic<int> g_gate{kGateNone};  // how world stops are seen (none: host tests, which park by hand)

bool world_running() {  // without world events: is a world running now (asked of the core before each lease)
    if (g_gate.load(std::memory_order_acquire) != kGateSession) return true;
    if (!g_api || g_api->size < offsetof(KilnApi, session) + sizeof(void*) || !g_api->session) return false;
    KilnSessionInfo s{};
    s.size = sizeof s;
    return g_api->session(&s) == KILN_OK && s.state != KILN_SESSION_NONE;
}

// Held across every read of the game's memory; a park waits until none is held.
class Lease {
public:
    Lease() {
        if (!world_running()) return;
        std::lock_guard lock(g_life_mu);
        if (g_parked) return;
        ++g_leases;
        held_ = true;
    }
    ~Lease() {
        if (!held_) return;
        std::lock_guard lock(g_life_mu);
        if (--g_leases == 0) g_life_cv.notify_all();
    }
    Lease(const Lease&) = delete;
    Lease& operator=(const Lease&) = delete;
    explicit operator bool() const { return held_; }

private:
    bool held_ = false;
};

// ---- the carried keys ----------------------------------------------------------------------------------------------------
// One copy's byte map (per word, bit i = byte i): numeric scalars, and blob headers (offsets, counts) it reaches.
struct Map {
    std::vector<uint8_t> scalar, structural;
    bool typed = false;  // from kiln.types; else no map (`from` says why)
    std::string from;
};

struct Carry {
    uint32_t handle = 0;
    uint8_t* served = nullptr;  // keep_alloc'd (never freed, writable): the served copy now
    size_t served_size = 0;
    uint64_t registration = 0;
    uint64_t epoch = 0;                  // a publication, base or new map: every read of the game's copy in flight is void
    std::vector<uint64_t> chunk_rev;     // per kChunk of span: a merge or write there voids the reads in flight of that chunk
    std::unordered_map<const uint8_t*, std::vector<uint8_t>> saved_claims;  // claims of a copy served before
    const uint8_t* game = nullptr;       // the game's copy the base was read from; nullptr: no base yet
    size_t game_size = 0;
    size_t span = 0;                     // whole words below both sizes (and below the base's length)
    std::vector<uint8_t> seen;           // the game's copy as last read (the base's length)
    std::vector<uint8_t> claimed;        // per word: a Kiln layer changed it
    std::vector<uint8_t> reported;       // per word: its kept change is in kiln.log (or counted past kLoggedKept)
    Map game_map;                        // the game's copy's map, from the base
    std::vector<uint8_t> scalar;         // per word: the bytes carried (scalar in both copies, or declared)
    std::vector<uint8_t> structural;     // per word: the game's blob headers (a change ends carrying)
    std::vector<std::pair<size_t, size_t>> chunks;  // per chunk holding carried bytes: its [lo, hi), whole words
    size_t scalar_bytes = 0;             // counted in g_total_scalar
    bool typed = false;                  // the map is kiln.types' (declared ranges are not used)
    std::string untyped_why;             // else why not
    std::string layout;                  // where the map came from
    uint64_t carried = 0, kept = 0, passes = 0;
    unsigned logged_passes = 0, logged_kept = 0;
};

std::mutex g_carry_mu;
uint64_t g_revision = 0;  // process-wide, under g_carry_mu
std::unordered_map<Key, Carry, KeyHash> g_carry;
std::vector<Key> g_order;  // the carried keys in the passes' round-robin order
size_t g_cursor_key = 0, g_cursor_chunk = 0;
std::unordered_map<const uint8_t*, Key> g_by_served;        // served copy -> key (carry_now, reads, declarations)
std::atomic<bool> g_any_served{false};  // g_by_served is not empty: resource_data / resource_read of other keys skip the lock
void served_changed_locked() { g_any_served.store(!g_by_served.empty(), std::memory_order_release); }
std::unordered_map<Key, std::string, KeyHash> g_carry_off;  // keys whose carrying ended, for the process: why
std::unordered_map<Key, std::vector<std::pair<size_t, size_t>>, KeyHash> g_declared;  // declared scalar ranges
size_t g_total_scalar = 0;

// The reads layers compose over, and the stores into the copies they read since.
struct OpenRead {
    std::thread::id thread;
    Key key;
    const uint8_t* copy;
    size_t size;
    uint64_t rev;  // g_revision when it was opened: journaled stores after it are newer
};
std::vector<OpenRead> g_reads;
struct Change {
    uint64_t rev;
    size_t word;
    uint64_t old;
};
std::unordered_map<const uint8_t*, std::vector<Change>> g_journal;

void trim_locked(const uint8_t* copy) {  // keep only the stores some open read of `copy` has not seen
    const auto j = g_journal.find(copy);
    if (j == g_journal.end()) return;
    uint64_t low = UINT64_MAX;
    for (const OpenRead& r : g_reads)
        if (r.copy == copy) low = std::min(low, r.rev);
    if (low == UINT64_MAX) return void(g_journal.erase(j));
    auto& v = j->second;
    v.erase(std::remove_if(v.begin(), v.end(), [&](const Change& c) { return c.rev <= low; }), v.end());
}
void close_reads_locked(const Key& k) {
    std::vector<const uint8_t*> copies;
    for (const OpenRead& r : g_reads)
        if (r.key == k) copies.push_back(r.copy);
    g_reads.erase(std::remove_if(g_reads.begin(), g_reads.end(), [&](const OpenRead& r) { return r.key == k; }), g_reads.end());
    for (const uint8_t* p : copies) trim_locked(p);
}
// A store into `copy` at `word` (it held `old`), at revision rev: journaled when a read of the copy is open from before it.
void journal_locked(const uint8_t* copy, size_t word, uint64_t old, uint64_t rev) {
    bool open = false;
    for (const OpenRead& r : g_reads)
        if (r.copy == copy && r.rev < rev) open = true;
    if (!open) return;
    std::vector<Change>& j = g_journal[copy];
    if (j.size() >= kMaxJournal) {  // reads open that long compare with the copy at their put
        g_reads.erase(std::remove_if(g_reads.begin(), g_reads.end(), [&](const OpenRead& r) { return r.copy == copy; }), g_reads.end());
        g_journal.erase(copy);
        return;
    }
    j.push_back({rev, word, old});
}

// ---- the game's copy -----------------------------------------------------------------------------------------------------
// The game's copy of `handle` now: its place and size, and (when `out`) bytes [lo, hi) of it, read between two lookups that
// agree. False: no copy, a copy that cannot be read, or one that moved meanwhile. Under a Lease.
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

// ---- maps: kiln.types ----------------------------------------------------------------------------------------------------
const KilnTypesApi* types_api() {
    static std::atomic<const KilnTypesApi*> cached{nullptr};
    if (const KilnTypesApi* t = cached.load(std::memory_order_acquire)) return t;
    if (!g_api || !g_api->service) return nullptr;
    const auto* t = static_cast<const KilnTypesApi*>(g_api->service(KilnStr{KILN_TYPES_SERVICE, sizeof(KILN_TYPES_SERVICE) - 1}, KILN_TYPES_VERSION));
    if (!t || t->header.size < offsetof(KilnTypesApi, type_field) + sizeof(void*) || !t->type_by_hash || !t->type_info || !t->type_field)
        return nullptr;
    cached.store(t, std::memory_order_release);
    return t;
}

bool numeric_kind(uint32_t kind) { return kind >= KILN_TYPE_BOOL && kind <= KILN_TYPE_BITMASK64; }

// One copy walked by its type: the scalars and blob headers it reaches, marked below mark_end.
class Walk {
public:
    Walk(const KilnTypesApi* api, const uint8_t* bytes, size_t size, size_t mark_end, Map* out)
        : api_(api), bytes_(bytes), size_(size), end_(std::min(mark_end, size)), out_(out) {}
    bool run(const KilnType* root) {
        walk(root, 0, 0);
        return !failed_;
    }
    size_t nodes() const { return nodes_; }

private:
    struct Rec {
        uint32_t kind = 0, size = 0;
        const KilnType* inner = nullptr;
        std::vector<std::pair<uint64_t, const KilnType*>> fields;
        bool ok = false;
    };
    const Rec* rec(const KilnType* t) {
        if (!t) return nullptr;
        auto [it, fresh] = recs_.try_emplace(t);
        Rec& r = it->second;
        if (fresh) {
            KilnTypeInfo info{};
            info.size = sizeof info;
            if (api_->type_info(t, &info) == KILN_OK) {
                r.kind = info.kind, r.size = info.type_size, r.inner = info.inner, r.ok = true;
                if (info.kind == KILN_TYPE_STRUCT)
                    for (uint32_t i = 0; i < info.field_count && r.ok; ++i) {
                        KilnTypeField f{};
                        if (api_->type_field(t, i, &f) != KILN_OK || !f.type) r.ok = false;
                        else r.fields.emplace_back(f.offset, f.type);
                    }
            }
        }
        return r.ok ? &r : nullptr;
    }
    void mark(std::vector<uint8_t>& m, size_t at, size_t n) {
        const size_t end = n > end_ ? end_ : std::min(end_, at + n);
        for (size_t i = at; i < end; ++i) m[i / kWord] |= static_cast<uint8_t>(1u << (i % kWord));
    }
    template <class T>
    bool get(size_t at, T* v) const {
        if (at > size_ || sizeof(T) > size_ - at) return false;
        std::memcpy(v, bytes_ + at, sizeof(T));
        return true;
    }
    bool target(size_t at, int64_t rel, size_t* out) const {  // a blob offset inside the copy
        const int64_t t = static_cast<int64_t>(at) + rel;
        if (t < 0 || static_cast<uint64_t>(t) >= size_) return false;
        *out = static_cast<size_t>(t);
        return true;
    }
    void walk(const KilnType* t, size_t at, unsigned depth) {
        if (failed_) return;
        if (++nodes_ > kMaxNodes || depth > kMaxDepth) {
            failed_ = true;
            return;
        }
        const Rec* r = rec(t);
        if (!r || at >= size_) return;  // a type kiln.types cannot describe: none of its bytes is carried
        const size_t room = size_ - at;
        switch (r->kind) {
            case KILN_TYPE_TYPEDEF: return walk(r->inner, at, depth + 1);
            case KILN_TYPE_STRUCT:
                if (r->size > room) return;
                if (r->inner) walk(r->inner, at, depth + 1);
                for (const auto& [off, ft] : r->fields)
                    if (off < r->size) walk(ft, at + static_cast<size_t>(off), depth + 1);
                return;
            case KILN_TYPE_STATIC_ARRAY: {
                const Rec* e = rec(r->inner);
                if (!e || !e->size) return;
                const size_t n = r->size / e->size;
                if (numeric_kind(e->kind)) return mark(out_->scalar, at, std::min(n * e->size, room));
                if (r->size > room) return;
                for (size_t i = 0; i < n && !failed_; ++i) walk(r->inner, at + i * e->size, depth + 1);
                return;
            }
            case KILN_TYPE_BLOB_ARRAY: {
                int32_t rel = 0;
                uint32_t count = 0;
                if (!get(at, &rel) || !get(at + 4, &count)) return;
                mark(out_->structural, at, 8);
                size_t data = 0;
                const Rec* e = rec(r->inner);
                if (!rel || !count || !e || !e->size || !target(at, rel, &data) || count > (size_ - data) / e->size) return;
                if (numeric_kind(e->kind)) return mark(out_->scalar, data, size_t{count} * e->size);
                for (uint32_t i = 0; i < count && !failed_; ++i) walk(r->inner, data + size_t{i} * e->size, depth + 1);
                return;
            }
            case KILN_TYPE_BLOB_OPTIONAL: {
                int32_t rel = 0;
                if (!get(at, &rel)) return;
                mark(out_->structural, at, 4);
                size_t data = 0;
                if (rel && target(at, rel, &data)) walk(r->inner, data, depth + 1);
                return;
            }
            case KILN_TYPE_BLOB_VARIANT: {
                uint32_t hash = 0, bytes = 0;
                int32_t rel = 0;
                if (!get(at, &hash) || !get(at + 4, &rel) || !get(at + 8, &bytes)) return;
                mark(out_->structural, at, 12);
                size_t data = 0;
                if (hash && target(at + 4, rel, &data) && bytes <= size_ - data) walk(api_->type_by_hash(hash), data, depth + 1);
                return;
            }
            case KILN_TYPE_BLOB_STRING: return mark(out_->structural, at, std::min<size_t>(r->size ? r->size : 8, room));
            default:
                // numeric scalars; GUIDs, references and the dynamic (pointer) kinds are never carried
                if (numeric_kind(r->kind) && r->size && r->size <= room) mark(out_->scalar, at, r->size);
                return;
        }
    }

    const KilnTypesApi* api_;
    const uint8_t* bytes_;
    size_t size_, end_;
    Map* out_;
    std::unordered_map<const KilnType*, Rec> recs_;
    size_t nodes_ = 0;
    bool failed_ = false;
};

// The map of one copy of a resource of type `type_hash` (its bytes, size), marked below mark_end. Outside g_carry_mu: it reads
// only the copy's blob headers, which no carry writes.
Map type_map(uint32_t type_hash, const uint8_t* bytes, size_t size, size_t mark_end) {
    Map m;
    m.scalar.assign(words_of(mark_end), 0);
    m.structural.assign(words_of(mark_end), 0);
    const KilnTypesApi* api = types_api();
    char b[96];
    if (!api) {
        m.from = "kiln.types is not here";
        return m;
    }
    const KilnType* root = api->type_by_hash(type_hash);
    if (!root) {
        std::snprintf(b, sizeof b, "kiln.types has no type 0x%08x", type_hash);
        m.from = b;
        return m;
    }
    Walk w(api, bytes, size, mark_end, &m);
    if (!w.run(root)) {
        std::snprintf(b, sizeof b, "its type is too deep or too large to map (%zu nodes)", w.nodes());
        m.from = b;
        std::fill(m.scalar.begin(), m.scalar.end(), 0);
        return m;
    }
    KilnTypeInfo info{};
    info.size = sizeof info;
    m.typed = true;
    m.from = api->type_info(root, &info) == KILN_OK && info.qualified_name.ptr
                 ? "kiln.types " + std::string(info.qualified_name.ptr, info.qualified_name.len)
                 : "kiln.types";
    return m;
}

// ---- keys ----------------------------------------------------------------------------------------------------------------
struct Line {
    int level;
    std::string text;
};
void flush_lines(const std::vector<Line>& lines) {
    for (const Line& l : lines) logf(l.level, "%s", l.text.c_str());
}
// Lines made under g_carry_mu, written by the FlushLines of the entry point once it let the lock go (declared before it).
thread_local std::vector<Line> t_lines;
struct FlushLines {
    FlushLines() = default;
    FlushLines(const FlushLines&) = delete;
    FlushLines& operator=(const FlushLines&) = delete;
    ~FlushLines() {
        std::vector<Line> lines;
        lines.swap(t_lines);
        flush_lines(lines);
    }
};

void unorder_locked(const Key& k) {
    const auto it = std::find(g_order.begin(), g_order.end(), k);
    if (it == g_order.end()) return;
    const size_t i = static_cast<size_t>(it - g_order.begin());
    g_order.erase(it);
    if (i < g_cursor_key) --g_cursor_key;
    else if (i == g_cursor_key) g_cursor_chunk = 0;
}
void drop_locked(const Key& k) {
    const auto it = g_carry.find(k);
    if (it == g_carry.end()) return;
    g_by_served.erase(it->second.served);
    served_changed_locked();
    g_total_scalar -= it->second.scalar_bytes;
    g_carry.erase(it);
    unorder_locked(k);
    close_reads_locked(k);
}
void stop_locked(const Key& k, const std::string& why, bool was_carried) {
    drop_locked(k);
    if (!g_carry_off.emplace(k, why).second) return;
    t_lines.push_back({KILN_LOG_WARN, was_carried ? "assets: resource " + key_str(k) + " is no longer kept in step with the game's copy: " + why +
                                                        "; writes of other mods to the game's copy no longer reach the copy the game reads"
                                                  : "assets: resource " + key_str(k) + " is not kept in step with the game's copy: " + why});
}

std::string based_line(const Key& k, const Carry& c) {
    return "assets: resource " + key_str(k) + ": kept in step with the game's copy (KILN_ASSET_PUT_GAME_LAYOUT; " + std::to_string(c.span) +
           " bytes, " + std::to_string(std::count(c.claimed.begin(), c.claimed.end(), 1)) + " word(s) set by Kiln's layers; " +
           std::to_string(c.scalar_bytes) + " scalar bytes carried, mapped by " + c.layout + ")";
}

// The base of a key from a copy of the game's copy (under g_carry_mu): the words the served copy changed from it are Kiln's.
void set_base_locked(Carry& c, const DataSpan& at, std::vector<uint8_t>&& whole, Map&& game_map) {
    c.game = at.data;
    c.game_size = static_cast<size_t>(at.size);
    c.seen = std::move(whole);  // whole words below both sizes
    c.span = c.seen.size();
    c.game_map = std::move(game_map);
    c.claimed.assign(words_of(c.span), 0);
    c.reported.assign(c.claimed.size(), 0);
    for (size_t w = 0; w < c.claimed.size(); ++w)
        if (std::memcmp(c.served + w * kWord, c.seen.data() + w * kWord, kWord) != 0) c.claimed[w] = 1;
}

// The carried bytes of a key from the served copy's map (under g_carry_mu): scalar in both copies' maps, else the declared
// ranges. Checks the budgets (false: the key was stopped). Every read of the game's copy in flight is void after it.
bool apply_map_locked(const Key& k, Carry& c, const Map& served_map) {
    const size_t words = words_of(c.span);
    c.scalar.assign(words, 0);
    c.structural.assign(words, 0);
    if (served_map.typed && c.game_map.typed) {
        for (size_t w = 0; w < words && w < served_map.scalar.size() && w < c.game_map.scalar.size(); ++w) {
            c.scalar[w] = served_map.scalar[w] & c.game_map.scalar[w];
            c.structural[w] = c.game_map.structural[w];
        }
        c.layout = served_map.from;
        c.typed = true;
    } else {
        size_t ranges = 0;
        if (const auto d = g_declared.find(k); d != g_declared.end())
            for (const auto& [off, len] : d->second) {
                ++ranges;
                for (size_t i = off; i < c.span && i - off < len; ++i) c.scalar[i / kWord] |= static_cast<uint8_t>(1u << (i % kWord));
            }
        if (!served_map.from.empty() || !c.game_map.from.empty()) c.untyped_why = !served_map.typed ? served_map.from : c.game_map.from;
        const std::string& why = c.untyped_why;
        c.typed = false;
        c.layout = ranges ? "declared ranges (" + why + ")" : "nothing yet: " + why + ", and no ranges declared scalar";
    }
    size_t bytes = 0;
    c.chunks.clear();
    for (size_t ci = 0; ci < chunks_of(c.span); ++ci) {
        size_t lo = SIZE_MAX, hi = 0;
        for (size_t w = ci * kChunk / kWord; w < words && w < (ci + 1) * kChunk / kWord; ++w)
            if (c.scalar[w]) {
                bytes += static_cast<size_t>(std::popcount(c.scalar[w]));
                lo = std::min(lo, w * kWord), hi = (w + 1) * kWord;
            }
        if (hi) c.chunks.emplace_back(lo, hi);
    }
    if (bytes > kMaxKeyScalar) {
        stop_locked(k, "its scalar data (" + std::to_string(bytes) + " bytes) is over the " + std::to_string(kMaxKeyScalar >> 20) +
                           " MiB one resource may carry", c.game != nullptr);
        return false;
    }
    if (g_total_scalar - c.scalar_bytes + bytes > kMaxTotalScalar) {
        stop_locked(k, "the carried resources' scalar data would pass " + std::to_string(kMaxTotalScalar >> 20) + " MiB (" +
                           std::to_string(g_total_scalar - c.scalar_bytes) + " bytes carried, " + std::to_string(bytes) + " more)",
                    c.game != nullptr);
        return false;
    }
    g_total_scalar = g_total_scalar - c.scalar_bytes + bytes;
    c.scalar_bytes = bytes;
    c.chunk_rev.assign(chunks_of(c.span), 0);
    c.epoch = ++g_revision;
    return true;
}

// One pass over [lo, hi) of a key's span (whole words, one chunk, under g_carry_mu): `now` holds the game's bytes [lo, hi) of
// the copy the base was read from; rev: this merge's revision. Returns the words carried; *layout_at: a blob header of the
// game's copy changed there (the caller ends carrying).
size_t merge_locked(const Key& k, Carry& c, size_t lo, size_t hi, const uint8_t* now, uint64_t rev, std::vector<Line>* lines,
                    size_t* layout_at) {
    ++c.passes;
    size_t carried = 0;
    for (size_t a = lo; a < hi; a += kWord) {
        const size_t w = a / kWord;
        const uint8_t* g = now + (a - lo);
        uint8_t* s = c.seen.data() + a;
        uint8_t changed = 0;
        for (unsigned i = 0; i < kWord; ++i)
            if (g[i] != s[i]) changed |= static_cast<uint8_t>(1u << i);
        if (!changed) continue;
        if (changed & c.structural[w]) {
            *layout_at = a;
            return carried;
        }
        const uint8_t take = changed & c.scalar[w];
        if (take && c.claimed[w]) {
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
        } else if (take) {
            // the scalar bytes that changed take the game's value; every other byte keeps the served copy's
            const uint64_t m = byte_mask(take);
            uint64_t gv = 0;
            std::memcpy(&gv, g, kWord);
            const uint64_t old = load_word(c.served + a);
            store_word(c.served + a, (old & ~m) | (gv & m));
            journal_locked(c.served, w, old, rev);
            ++carried;
        }
        std::memcpy(s, g, kWord);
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

// [lo, hi) of one chunk of a key (whole words): the game's copy read (outside the lock), then merged.
size_t carry_range(const Key& k, uint32_t handle, size_t lo, size_t hi) {
    FlushLines flush;
    Lease lease;
    if (!lease) return 0;
    DataSpan at{};
    if (!read_game(handle, 0, 0, nullptr, &at)) return 0;
    uint64_t epoch = 0, rev = 0;
    const size_t ci = lo / kChunk;
    {
        std::lock_guard lock(g_carry_mu);
        const auto it = g_carry.find(k);
        if (it == g_carry.end() || it->second.handle != handle || !it->second.game) return 0;
        const Carry& c = it->second;
        if (static_cast<size_t>(at.size) != c.game_size) {
            stop_locked(k, "the game's copy changed its size (" + std::to_string(c.game_size) + " -> " + std::to_string(at.size) + " bytes)", true);
            return 0;
        }
        if (at.data != c.game) {
            stop_locked(k, "the game's copy moved (loaded again)", true);
            return 0;
        }
        hi = std::min(hi, c.span);
        if (lo >= hi || ci >= c.chunk_rev.size()) return 0;
        epoch = c.epoch;
        rev = c.chunk_rev[ci];
    }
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
        // Game reads are outside this lock: never merge bytes read before a newer merge of the chunk, or of another copy.
        if (c.epoch != epoch || c.chunk_rev[ci] != rev || read.data != c.game || static_cast<size_t>(read.size) != c.game_size) return 0;
        const uint64_t now_rev = ++g_revision;
        size_t layout_at = SIZE_MAX;
        carried = merge_locked(k, c, lo, hi, buf, now_rev, &lines, &layout_at);
        if (layout_at != SIZE_MAX) stop_locked(k, "the game's copy changed its layout (a blob header at " + hex(layout_at) + ")", true);
        else c.chunk_rev[ci] = now_rev;
    }
    flush_lines(lines);
    return carried;
}

// A key with no base (its game copy could not be read at serve): the base and both maps from the game's copy now.
void take_base(const Key& k, uint32_t handle) {
    FlushLines flush;
    Lease lease;
    if (!lease) return;
    DataSpan at{};
    if (!read_game(handle, 0, 0, nullptr, &at)) return;
    uint64_t epoch = 0;
    const uint8_t* served = nullptr;
    size_t served_size = 0;
    {
        std::lock_guard lock(g_carry_mu);
        const auto it = g_carry.find(k);
        if (it == g_carry.end() || it->second.handle != handle || it->second.game) return;
        if (at.size > kMaxSpan) return stop_locked(k, "the game's copy is over 64 MiB (" + std::to_string(at.size) + " bytes)", false);
        epoch = it->second.epoch, served = it->second.served, served_size = it->second.served_size;
    }
    const size_t n = std::min(static_cast<size_t>(at.size), served_size) / kWord * kWord;
    std::vector<uint8_t> base(n);
    DataSpan read{};
    if (!read_game(handle, 0, n, base.data(), &read) || read.data != at.data || read.size != at.size) return;
    Map game_map = type_map(k.type, base.data(), n, n);
    const Map served_map = type_map(k.type, served, served_size, n);
    std::vector<Line> lines;
    {
        std::lock_guard lock(g_carry_mu);
        const auto it = g_carry.find(k);
        if (it == g_carry.end() || it->second.handle != handle || it->second.game || it->second.epoch != epoch) return;
        Carry& c = it->second;
        set_base_locked(c, read, std::move(base), std::move(game_map));
        if (apply_map_locked(k, c, served_map)) lines.push_back({KILN_LOG_INFO, based_line(k, c)});
    }
    flush_lines(lines);
}

#ifndef KILN_ASSETS_CATALOG_TEST
std::atomic<bool> g_poller{false};
void start_poller() {
    if (g_poller.exchange(true)) return;
    try {
        std::thread([] {
            for (;;) {
                {
                    std::unique_lock lock(g_life_mu);
                    g_poll_cv.wait_for(lock, std::chrono::milliseconds(250), [] { return g_exit; });
                    if (g_exit) return;
                }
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

void KILN_CALL on_world(const KilnWorldEvent* e, void*) {
    if (!e || (e->kind != KILN_WORLD_SERVER && e->kind != KILN_WORLD_CLIENT)) return;
    if (e->event == KILN_WORLD_STOPPING) carry_park("a world is stopping");
    else if (e->event == KILN_WORLD_STARTED) carry_resume();
}

}  // namespace

void carry_park(const char* why) {
    std::unique_lock lock(g_life_mu);
    const bool was = g_parked;
    g_parked = true;
    g_parked_now.store(true, std::memory_order_release);
    const bool idle = g_life_cv.wait_for(lock, kParkWait, [] { return g_leases == 0; });
    const unsigned left = g_leases;
    lock.unlock();
    if (!idle)
        LOGW("assets: %u read(s) of the game's copies were still running when carrying paused (%s); gave up waiting after %lld ms",
             left, why, static_cast<long long>(kParkWait.count()));
    else if (!was)
        LOGD("assets: carrying served copies paused: %s", why);
}

void carry_resume() {
    std::lock_guard lock(g_life_mu);
    if (g_exit || !g_parked) return;
    g_parked = false;
    g_parked_now.store(false, std::memory_order_release);
}

void carry_unload() {
    {
        std::lock_guard lock(g_life_mu);
        g_exit = true;
    }
    g_poll_cv.notify_all();
    carry_park("the process is exiting");
}

void carry_lifecycle(const KilnApi* api, KilnOwner owner) {
    KilnHandle h{};
    const bool events = api && api->size >= offsetof(KilnApi, subscribe_world) + sizeof(void*) && api->subscribe_world &&
                        api->subscribe_world(owner, &on_world, nullptr, &h) == KILN_OK;
    KilnSessionInfo s{};
    s.size = sizeof s;
    const bool stops = events && api->size >= offsetof(KilnApi, session) + sizeof(void*) && api->session && api->session(&s) == KILN_OK &&
                       s.lifecycle;
    g_gate.store(stops ? kGateEvents : kGateSession, std::memory_order_release);
    if (!stops)
        LOGI("assets: world stops are not seen here: served copies are kept in step with the game's copies only while a world runs "
             "(asked before each read)");
}

void carry_note_read(const uint8_t* copy) {
    if (!g_any_served.load(std::memory_order_acquire)) return;  // nothing carried: no lock on a plain read
    std::lock_guard lock(g_carry_mu);
    const auto at = g_by_served.find(copy);
    if (at == g_by_served.end()) return;
    const auto it = g_carry.find(at->second);
    if (it == g_carry.end()) return;
    const std::thread::id me = std::this_thread::get_id();
    for (OpenRead& r : g_reads)
        if (r.thread == me && r.key == at->second) {
            const uint8_t* was = r.copy;
            r.copy = copy, r.size = it->second.served_size, r.rev = g_revision;
            trim_locked(was);
            if (was != copy) trim_locked(copy);
            return;
        }
    if (g_reads.size() >= kMaxReads) {
        const auto oldest = std::min_element(g_reads.begin(), g_reads.end(), [](const OpenRead& a, const OpenRead& b) { return a.rev < b.rev; });
        const uint8_t* was = oldest->copy;
        g_reads.erase(oldest);
        trim_locked(was);
    }
    g_reads.push_back({me, at->second, copy, it->second.served_size, g_revision});
}

void carry_served_locked(const Key& key, uint32_t handle, const uint8_t* served, size_t size, uint64_t registration, const char* off_why) {
    FlushLines flush;
    bool tracked = false;
    size_t seen_len = 0;
    {
        std::lock_guard lock(g_carry_mu);
        if (g_carry_off.count(key)) return;
        const auto it = g_carry.find(key);
        tracked = it != g_carry.end();
        if (off_why) return stop_locked(key, off_why, tracked);
        if (tracked && it->second.served == served && it->second.handle == handle) return;  // the same copy: nothing new
        if (tracked && it->second.game) seen_len = it->second.seen.size();
    }
    // Outside the carry lock (store.cpp's g_mu is held): a key with no base reads the game's copy now; the served copy's map.
    DataSpan at{};
    std::vector<uint8_t> base;
    Map game_map;
    std::string too_big;
    if (!seen_len) {
        Lease lease;
        DataSpan first{};
        if (lease && read_game(handle, 0, 0, nullptr, &first)) {
            if (first.size > kMaxSpan) {
                too_big = "the game's copy is over 64 MiB (" + std::to_string(first.size) + " bytes)";
            } else {
                const size_t n = std::min(static_cast<size_t>(first.size), size) / kWord * kWord;
                base.resize(n);
                if (read_game(handle, 0, n, base.data(), &at) && at.data == first.data && at.size == first.size) {
                    game_map = type_map(key.type, base.data(), n, n);
                } else {
                    base.clear();
                    at = DataSpan{};
                }
            }
        }
    }
    const Map served_map = type_map(key.type, served, size, seen_len ? seen_len : base.size());
    std::vector<Line> lines;
    {
        std::lock_guard lock(g_carry_mu);
        if (g_carry_off.count(key)) return;
        if (!too_big.empty()) return stop_locked(key, too_big, false);
        auto [it, fresh] = g_carry.try_emplace(key);
        Carry& c = it->second;
        uint8_t* now = const_cast<uint8_t*>(served);  // keep_alloc'd and never freed: Kiln's own memory
        if (!fresh && c.handle != handle) return stop_locked(key, "the game's resource handle changed", true);
        if (fresh || !c.game) {
            if (fresh) g_order.push_back(key);
            else g_by_served.erase(c.served);
            c.handle = handle;
            c.served = now;
            c.served_size = size;
            c.registration = registration;
            c.epoch = ++g_revision;
            g_by_served[now] = key;
            served_changed_locked();
            close_reads_locked(key);
            if (at.data && !base.empty() && served_map.scalar.size() == words_of(base.size())) {
                set_base_locked(c, at, std::move(base), std::move(game_map));
                if (!apply_map_locked(key, c, served_map)) return;
                lines.push_back({KILN_LOG_INFO, based_line(key, c)});
            }
            start_poller();
        } else {
            const uint8_t* old = c.served;
            const size_t old_size = c.served_size;
            const size_t span = std::min(size / kWord * kWord, c.seen.size());
            c.saved_claims[old] = c.claimed;
            const auto saved = c.saved_claims.find(now);
            const bool restored = saved != c.saved_claims.end();
            if (restored) c.claimed = saved->second;
            const bool newer = !restored && registration > c.registration;
            c.claimed.resize(words_of(span), 0);
            c.reported.resize(c.claimed.size(), 0);
            size_t claimed = 0, took = 0;
            std::vector<size_t> resync;  // words to bring in step with the game's copy once the map is known
            if (newer) {
                // The read `now` was composed over: this thread's open read of the key, else every open read of it (a layer
                // that read on another thread), else the copy served now. A word as such a read could see it (the copy's
                // bytes now, or a value the journal says it held since the read) is the layer's unedited word; only what the
                // layer changed is its claim.
                struct Base {
                    const uint8_t* copy;
                    size_t size;
                    std::unordered_multimap<size_t, uint64_t> since;  // stores into the copy after the read: old values
                };
                const std::thread::id me = std::this_thread::get_id();
                std::vector<Base> bases;
                const uint8_t* mine = nullptr;
                for (int pass = 0; pass < 2 && bases.empty(); ++pass)
                    for (const OpenRead& x : g_reads) {
                        if (x.key != key || (pass == 0 && x.thread != me)) continue;
                        Base b{x.copy, x.size, {}};
                        if (const auto j = g_journal.find(x.copy); j != g_journal.end())
                            for (const Change& ch : j->second)
                                if (ch.rev > x.rev) b.since.emplace(ch.word, ch.old);
                        bases.push_back(std::move(b));
                        if (pass == 0) mine = x.copy;
                    }
                if (bases.empty()) bases.push_back({old, old_size, {}});
                const bool same = std::all_of(bases.begin(), bases.end(), [&](const Base& b) { return b.copy == old; });
                for (size_t w = 0; w < c.claimed.size(); ++w) {
                    const size_t a = w * kWord;
                    const uint64_t nv = plain_word(now + a);
                    bool unedited = false;
                    for (const Base& b : bases) {
                        if (unedited || a + kWord > b.size) continue;
                        unedited = nv == load_word(b.copy + a);
                        for (auto [i, e] = b.since.equal_range(w); !unedited && i != e; ++i) unedited = i->second == nv;
                    }
                    if (unedited) {
                        // the layer left the word as it read it: no claim of its own, and the value served now (a carry since)
                        if (same && a + kWord <= old_size) {
                            const uint64_t cur = load_word(old + a);
                            if (cur != nv) store_word(now + a, cur), ++took;
                        } else if (!same && !c.claimed[w]) {
                            resync.push_back(w);
                        }
                    } else if (std::memcmp(now + a, c.seen.data() + a, kWord) == 0) {
                        c.claimed[w] = 0;  // an edit back to the game's value claims nothing (and ends an earlier claim)
                    } else if (!c.claimed[w]) {
                        c.claimed[w] = 1, ++claimed;
                    }
                }
                if (mine) {  // this thread's read is used up by its put
                    g_reads.erase(std::remove_if(g_reads.begin(), g_reads.end(), [&](const OpenRead& x) { return x.key == key && x.thread == me; }),
                                  g_reads.end());
                    trim_locked(mine);
                }
            } else {
                // an older item served again (the newer one was taken off): its unclaimed words from the game's copy
                for (size_t w = 0; w < c.claimed.size(); ++w)
                    if (!c.claimed[w]) resync.push_back(w);
            }
            g_by_served.erase(old);
            c.served = now;
            c.served_size = size;
            c.registration = std::max(c.registration, registration);
            c.span = span;
            g_by_served[now] = key;
            served_changed_locked();
            if (!apply_map_locked(key, c, served_map)) return;
            size_t synced = 0;
            const uint64_t rev = ++g_revision;
            for (const size_t w : resync) {
                const size_t a = w * kWord;
                if (!c.scalar[w]) continue;
                const uint64_t m = byte_mask(c.scalar[w]);
                const uint64_t cur = load_word(now + a), want = (cur & ~m) | (plain_word(c.seen.data() + a) & m);
                if (cur == want) continue;
                store_word(now + a, want);
                journal_locked(now, w, cur, rev);
                ++synced;
            }
            if (claimed || took || synced)
                lines.push_back({KILN_LOG_INFO, "assets: resource " + key_str(key) + ": " +
                                                    (newer ? std::to_string(claimed) + " more word(s) set by a later Kiln layer; " +
                                                                 std::to_string(took + synced) +
                                                                 " word(s) it left as read keep the value served now"
                                                           : std::to_string(synced) +
                                                                 " word(s) of the copy served again brought in step with the game's copy")});
        }
    }
    flush_lines(lines);
}

void carry_forget_locked(const Key& key) {
    {
        std::lock_guard lock(g_carry_mu);
        if (!g_carry.count(key)) return;
        drop_locked(key);
    }
    LOGD("assets: resource %s is not served as an override any more: not kept in step with the game's copy", key_str(key).c_str());
}

bool carry_tracked(const Key& key) {
    std::lock_guard lock(g_carry_mu);
    return g_carry.count(key) != 0;
}

std::vector<Key> carry_keys() {
    std::lock_guard lock(g_carry_mu);
    return g_order;
}

size_t carry_poll() {
    struct Item {
        Key k;
        uint32_t handle;
        size_t lo, hi;
    };
    std::vector<std::pair<Key, uint32_t>> unbased;
    std::vector<Item> plan;
    {
        std::lock_guard lock(g_carry_mu);
        size_t total = 0;
        for (const Key& k : g_order) {
            const Carry& c = g_carry.at(k);
            if (!c.game) unbased.emplace_back(k, c.handle);
            else total += c.chunks.size();
        }
        // round robin from where the last pass stopped, at most kScanBudget bytes
        const size_t n = g_order.size();
        if (g_cursor_key >= n) g_cursor_key = 0, g_cursor_chunk = 0;
        size_t budget = kScanBudget, planned = 0;
        while (planned < total && budget) {
            const Carry& c = g_carry.at(g_order[g_cursor_key]);
            if (!c.game || g_cursor_chunk >= c.chunks.size()) {
                g_cursor_key = (g_cursor_key + 1) % n, g_cursor_chunk = 0;
                continue;
            }
            const auto [lo, hi] = c.chunks[g_cursor_chunk++];
            plan.push_back({g_order[g_cursor_key], c.handle, lo, hi});
            budget -= std::min(budget, hi - lo);
            ++planned;
        }
    }
    for (const auto& [k, h] : unbased) take_base(k, h);
    size_t carried = 0;
    for (const Item& i : plan) carried += carry_range(i.k, i.handle, i.lo, i.hi);
    return carried;
}

uint32_t carry_now(const void* data, size_t offset, size_t length) {
    if (!data) return 0;
    Key k{};
    uint32_t handle = 0;
    std::vector<std::pair<size_t, size_t>> ranges;
    {
        std::lock_guard lock(g_carry_mu);
        const auto at = g_by_served.find(static_cast<const uint8_t*>(data));
        if (at == g_by_served.end()) return 0;
        k = at->second;
        const Carry& c = g_carry.at(k);
        handle = c.handle;
        if (!length || offset > SIZE_MAX - length || !c.game) return 1;
        // only the requested range, in its chunks: the lock is never held for more than one chunk
        const size_t lo = offset / kWord * kWord, hi = std::min(c.span, (offset + length + kWord - 1) / kWord * kWord);
        for (size_t a = lo; a < hi; a = (a / kChunk + 1) * kChunk) ranges.emplace_back(a, std::min(hi, (a / kChunk + 1) * kChunk));
    }
    for (const auto& [lo, hi] : ranges) carry_range(k, handle, lo, hi);
    return 1;
}

uint32_t carry_scalars(const void* data, size_t offset, size_t length, size_t stride, size_t count) {
    if (!data || !length || !count || (count > 1 && stride < length)) return 0;
    FlushLines flush;
    std::lock_guard lock(g_carry_mu);
    const auto at = g_by_served.find(static_cast<const uint8_t*>(data));
    if (at == g_by_served.end()) return 0;
    const Key k = at->second;
    auto& d = g_declared[k];
    bool added = false;
    for (size_t i = 0; i < count && offset <= SIZE_MAX - i * stride; ++i) {
        const std::pair<size_t, size_t> r{offset + i * stride, length};
        if (std::find(d.begin(), d.end(), r) == d.end()) d.push_back(r), added = true;
    }
    Carry& c = g_carry.at(k);
    if (!added || !c.game || c.typed) return 1;
    // no type map for the key: the declared ranges are its map (a map of the served copy is not needed for them)
    apply_map_locked(k, c, Map{});
    return 1;
}

CarryWrite carry_exchange(const Key& key, const void* expected_full, size_t size, size_t offset, uint32_t width, uint64_t expected,
                          uint64_t desired, uint64_t* observed, uint64_t (*session_now)(void*), void* user, uint64_t expected_session) {
    std::lock_guard lock(g_carry_mu);
    const auto it = g_carry.find(key);
    if (it == g_carry.end() || !it->second.game) return CarryWrite::not_carried;
    // the caller's session may have ended while it waited for this lock
    if (g_parked_now.load(std::memory_order_acquire) || (session_now && session_now(user) != expected_session)) return CarryWrite::stale;
    Carry& c = it->second;
    if (!(width == 1 || width == 2 || width == 4 || width == 8) || offset % width || offset > c.span || width > c.span - offset)
        return CarryWrite::outside;
    const size_t w = offset / kWord;  // aligned and at most 8 bytes: one word
    const uint8_t bits = static_cast<uint8_t>(((1u << width) - 1u) << (offset % kWord));
    if ((c.scalar[w] & bits) != bits) return CarryWrite::outside;  // not a numeric scalar of both copies
    if (c.claimed[w]) return CarryWrite::kiln_word;
    uint8_t* p = c.served + offset;
    const uint64_t now = load_scalar(p, width);
    if (observed) *observed = now;
    if (size != c.served_size || std::memcmp(expected_full, c.served, size) != 0 || now != expected) return CarryWrite::conflict;
    const uint64_t old = load_word(c.served + w * kWord), rev = ++g_revision;
    store_scalar(p, width, desired);
    journal_locked(c.served, w, old, rev);
    c.chunk_rev[offset / kChunk] = rev;
    return CarryWrite::written;
}

std::string carry_status_json() {
    std::lock_guard lock(g_carry_mu);
    std::string out = "\"carried\":[";
    bool first = true;
    for (const Key& k : g_order) {
        const Carry& c = g_carry.at(k);
        char b[384];
        std::snprintf(b, sizeof b,
                      "%s{\"key\":\"%s\",\"based\":%s,\"bytes\":%zu,\"scalarBytes\":%zu,\"kilnWords\":%zu,\"carried\":%llu,\"kept\":%llu,"
                      "\"passes\":%llu,\"layout\":\"",
                      first ? "" : ",", key_str(k).c_str(), c.game ? "true" : "false", c.span, c.scalar_bytes,
                      static_cast<size_t>(std::count(c.claimed.begin(), c.claimed.end(), 1)), static_cast<unsigned long long>(c.carried),
                      static_cast<unsigned long long>(c.kept), static_cast<unsigned long long>(c.passes));
        out += b + json_esc(c.layout) + "\"}";
        first = false;
    }
    out += "],\"carriedOff\":[";
    first = true;
    for (const auto& [k, why] : g_carry_off) {
        out += std::string(first ? "" : ",") + "{\"key\":\"" + key_str(k) + "\",\"why\":\"" + json_esc(why) + "\"}";
        first = false;
    }
    const int gate = g_gate.load(std::memory_order_acquire);
    char b[256];
    std::snprintf(b, sizeof b,
                  "],\"carryState\":{\"paused\":%s,\"worldStops\":\"%s\",\"scalarBytes\":%zu,\"scalarBytesMax\":%zu,\"passBytes\":%zu,"
                  "\"openReads\":%zu}",
                  g_parked_now.load(std::memory_order_acquire) ? "true" : "false",
                  gate == kGateEvents ? "events" : gate == kGateSession ? "session" : "none", g_total_scalar, kMaxTotalScalar, kScanBudget,
                  g_reads.size());
    return out + b;
}

}  // namespace ka
