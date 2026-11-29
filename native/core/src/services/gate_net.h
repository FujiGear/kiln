// SPDX-License-Identifier: MIT
// The Gate in multiplayer (G1b; out/gate-design/DESIGN.md 2.6, 2.7): the server owns every shared instance registry; a
// client's Gate has views, and writes of server-owned fields become requests over the channel kiln:gate (Kiln.Network).
// This file is the pure part (std + nlohmann, no game, no threads), used by gate_net_service.cpp:
//  - requests: the client's outbox (what the core's request sink was handed) and the request codec. A request comes from
//    another machine, which may be hostile: decode_request bounds and checks every member, and refuses what a client may
//    never ask (raw writes, writes applied at once);
//  - views: per peer, the Kiln-only values (the holds) of the keys in its interest set, as numbered updates with the
//    changes since the last one, within a byte budget (4 KiB/s a peer: what does not fit waits and its newest state goes
//    later), one snapshot of at most 64 KiB at a join; the client's store takes an update only right after the one it
//    names, else it asks for a reset.
#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "services/kiln_gate.h"

namespace kiln::gate_net {

inline constexpr uint32_t kVersion = 1;                     // kiln:gate v1 (requests and updates)
inline constexpr size_t kPeerBytesPerSecond = 4096;         // DESIGN 2.7: the cap of one peer's view updates
inline constexpr size_t kJoinSnapshotBytes = 64 * 1024;     // one snapshot after a join (or a reset), at most this
inline constexpr size_t kMaxRefBytes = 512, kMaxModBytes = 128, kMaxSourceBytes = 256;
inline constexpr size_t kMaxJsonBytes = 64 * 1024;          // a request's list or action arguments
inline constexpr size_t kMaxRequestBytes = kMaxJsonBytes + 4096;
inline constexpr size_t kOutboxLimit = 256;                 // requests waiting on a client for the channel
inline constexpr size_t kMaxUpdateEntries = 4096;           // what a client accepts in one update

struct Key {
    uint32_t kind = 0;
    uint64_t a = 0, b = 0;
    friend bool operator==(const Key&, const Key&) = default;
    friend bool operator<(const Key& x, const Key& y) {
        return x.kind != y.kind ? x.kind < y.kind : x.a != y.a ? x.a < y.a : x.b < y.b;
    }
};

// ---- requests ----
struct Request {
    uint64_t ticket = 0;      // the client's ticket (the result goes back under it)
    std::string ref;          // "creatureState[e:4711.3].attributes.stamina"
    uint32_t kind = KILN_GATE_ONCE;
    uint32_t op = KILN_GATE_OP_SET;
    KilnContentValue value{};
    std::string json;         // list ops, action arguments
    uint32_t removal = KILN_GATE_REMOVAL_DEFAULT;
    uint32_t flags = 0;
    std::string mod;          // the client mod that asked
    std::string source;       // its label
};
std::string_view utf8_prefix(std::string_view text, size_t limit);
std::string encode_request(const Request& r);
// false (why says what) for anything a client may not send; the request is then refused, never applied.
bool decode_request(std::string_view text, Request& out, std::string& why);

class Outbox {
public:
    bool push(Request r);                // false: full (the write is refused gate:queue_full)
    std::vector<Request> take();         // everything waiting, oldest first
    size_t size() const { return q_.size(); }
private:
    std::deque<Request> q_;
};

// ---- views ----
struct Hold {
    std::string mod, label;
    uint32_t kind = 0;          // KILN_GATE_PIN .. RANGE
    KilnContentValue lo{}, hi{};
    uint32_t generation = 0;
};
struct Entry {                  // one (registry, field, key)'s Kiln-only view
    std::string registry, field;
    Key key;
    std::vector<Hold> holds;    // empty: gone
};
std::string entry_id(const std::string& registry, const std::string& field, const Key& key);

// The server's side: the world's holds and, per peer, what it was sent.
class Views {
public:
    // The world's holds now (when the core's change serial moved). Entries keep the order of `entries`.
    void update(std::vector<Entry> entries);
    // The keys that have a hold: the caller works out each peer's interest set on these.
    std::vector<Key> keys() const;
    // The peer's next update: the changes for the keys in `interest` since its last update, at most `budget` bytes
    // (removals first; what does not fit waits, and then goes in its newest state). reset: start the peer over (a join,
    // a reported loss): a reset with everything in interest. "" when there is nothing to send.
    std::string next(uint32_t peer, const std::vector<Key>& interest, size_t budget, bool reset);
    void forget(uint32_t peer);
    size_t peers() const { return peers_.size(); }
    size_t waiting(uint32_t peer) const;  // entries that changed for the peer and did not fit yet

private:
    struct Sent {
        std::string text;  // the entry's JSON as sent
        std::string gone;  // its removal item ({"r", "f", "k"})
    };
    struct Peer {
        std::map<std::string, Sent> sent;  // entry id -> what it holds
        uint32_t seq = 0;
        size_t waiting = 0;
        uint64_t version = 0, interest = 0;  // what its last pass saw: nothing moved since, nothing to do
    };
    struct Cached {                        // one entry with holds, its JSON made once per update (not once per peer)
        std::string id, text, gone;
    };
    std::vector<Cached> cached_;
    std::map<Key, std::vector<size_t>> by_key_;  // key -> its entries in cached_ (a pass looks up only a peer's keys)
    std::map<uint32_t, Peer> peers_;
    uint32_t next_seq_ = 1;
    uint64_t version_ = 1;  // moves at every update
};

// The client's side: the server's views as the updates left them.
class ViewStore {
public:
    // Applies an update. False (nothing applied) when it is malformed or does not follow the last one taken (the client
    // then asks the server to start it over). `changed`: every entry that changed (holds empty: gone).
    bool apply(std::string_view update, std::vector<Entry>& changed, std::string& why);
    void clear(std::vector<Entry>& changed);
    uint32_t last() const { return last_; }
    const std::map<std::string, Entry>& entries() const { return entries_; }

private:
    std::map<std::string, Entry> entries_;
    uint32_t last_ = 0;
};

}  // namespace kiln::gate_net
