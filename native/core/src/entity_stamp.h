// SPDX-License-Identifier: MIT
// Kiln-internal, header-only: Kiln.Api's entity identity stamps (EntityRef.Serial) as the Gate's native binders check them
// (fix-entityref-key, dev.32: GateKey.Of(EntityRef) never matched creatureState, playerState's claim or frame).
//
// A Gate entity key (KILN_GATE_KEY_ENTITY) names its entity by id (a) and, in b:
//   0              the entity alive under the id now (Kiln.Gate's GateKey.Of(EntityId); text e:<id>);
//   1 .. 2^32-1    kiln.world's generation of the id (text e:<id>.<generation>; the old APIs' notes, gate_note.h);
//   a stamp        Kiln.Gate's GateKey.Of(EntityRef): the ref's serial as Kiln.Api's identity sources made it
//                  (managed/Kiln.Api/Identity.cs IdentitySources.Stamp: bits 60-63 = the source's place + 1, bits 0-59 its
//                  value, never 0); text e:<id>.<serial>, decimal, as GateKey.ToString prints it.
// A stamp names one spawn or one player session: the key is the entity's only while the entity carries that stamp now
// (key_alive GONE otherwise, so the Gate answers gate:stale_key). The binders derive the stamp an entity carries now the way
// the managed sources do, from the same native state:
//   Players (place 0, bits 60-63 = 1; ids 1..1023): the session in the slot now, Kiln.Players PlayerIdentity.StampOf over
//       kiln.players' record: bit 59 set, bits 34..58 the connection handle's generation (handle >> 6, its low 25 bits),
//       bits 0..33 the join step (its low 34 bits);
//   Items (place 1, = 2): Kiln.Items' instance stamp (itemState's binder, items/gate_items.cpp; never a creature or frame
//       key's);
//   Spawn (place 2, = 3; ids above 1023): Kiln.Spawn SpawnStampSource.StampOf over kiln.spawn's entity_info: the entity's
//       SpawnTime (bit 59 clear) when it has one, else its live tracker record's serial (bit 59 set), else none (the ref
//       then carries serial 0, which is "now").
// Both sides are pinned to the same values: Kiln.Players.Tests / Kiln.Spawn's stamp tests and the native binder tests.
#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include <utility>

#include "kiln_api.h"
#include "services/kiln_players.h"
#include "services/kiln_spawn.h"

namespace kiln::entitystamp {

// bits 60-63 of a stamp: its source's place + 1 (IdentitySources' EntitySourceOrder)
inline constexpr uint32_t kPlayers = 1, kItems = 2, kSpawn = 3;
inline constexpr uint64_t kValueMask = (1ull << 60) - 1;
// the largest player-range entity id (EntityId.IsPlayer: the engine's reserved ids 1..1023)
inline constexpr uint32_t kMaxPlayerId = 1023;

// The place of a stamp (kPlayers, kItems, kSpawn), 0 for anything else: a kiln.world generation (<= 2^32-1), 0, or a
// number no source makes.
inline uint32_t place_of(uint64_t b) {
    const uint32_t p = static_cast<uint32_t>(b >> 60);
    return p >= kPlayers && p <= kSpawn && (b & kValueMask) != 0 ? p : 0;
}

// Kiln.Players PlayerIdentity.StampOf of a session: its connection handle and the step kiln.players saw it join. Never 0.
inline uint64_t player(uint32_t handle, uint64_t joined_step) {
    constexpr uint64_t kMark = 1ull << 59, kStepMask = (1ull << 34) - 1, kGenMask = (1ull << 25) - 1;
    const uint64_t value = kMark | (((static_cast<uint64_t>(handle) >> 6) & kGenMask) << 34) | (joined_step & kStepMask);
    return static_cast<uint64_t>(kPlayers) << 60 | value;
}

// Kiln.Spawn SpawnStampSource.StampOf: the SpawnTime when the entity has one (and its low 59 bits are not all 0), else the
// tracker serial of its live record (0: not tracked), else 0 (no stamp).
inline uint64_t spawn(bool has_spawn_time, int64_t spawn_time, uint64_t tracker_serial) {
    constexpr uint64_t kRange = 1ull << 59, kMask = kRange - 1;
    if (has_spawn_time && (static_cast<uint64_t>(spawn_time) & kMask) != 0)
        return static_cast<uint64_t>(kSpawn) << 60 | (static_cast<uint64_t>(spawn_time) & kMask);
    if ((tracker_serial & kMask) != 0) return static_cast<uint64_t>(kSpawn) << 60 | kRange | (tracker_serial & kMask);
    return 0;
}

// The production source of the stamp an entity carries now, over kiln.players (any thread: its last Pre snapshot) and
// kiln.spawn (entity_info: the tick thread only), looked up lazily through the DLL's KilnApi (either may load later).
class Source {
public:
    void init(const KilnApi* api) { api_.store(api, std::memory_order_release); }

    // the stamp entity e carries now in `place` (kPlayers or kSpawn); false: none (no player in game there, no such entity,
    // it has no stamp, the service is not here, kiln.spawn asked off the tick thread)
    bool now(uint32_t e, uint32_t place, uint64_t* out) {
        if (!e || !out) return false;
        if (place == kPlayers) {
            if (e > kMaxPlayerId) return false;
            const KilnPlayersApi* p = players();
            KilnPlayer pl{};
            pl.size = sizeof pl;
            if (!p || p->get(e, &pl) != KILN_OK || pl.state != KILN_PLAYER_IN_GAME || pl.entity != e) return false;
            *out = player(pl.handle, pl.joined_step);
            return true;
        }
        if (place == kSpawn) {
            if (e <= kMaxPlayerId) return false;  // a player-range id carries a Players stamp, never kiln.spawn's
            const KilnSpawnApi* s = spawn_table();
            KilnEntitySnapshot sn{};
            sn.size = sizeof sn;
            if (!s || s->entity_info(e, &sn) != KILN_OK) return false;
            *out = spawn(sn.has_spawn_time != 0, sn.spawn_time, sn.tracked ? sn.serial : 0);
            return *out != 0;
        }
        return false;
    }

private:
    template <class T>
    const T* table(const char* name, uint32_t version, size_t need) {
        const KilnApi* api = api_.load(std::memory_order_acquire);
        const auto* t = api ? static_cast<const T*>(api->service(KilnStr{name, std::strlen(name)}, version)) : nullptr;
        return t && t->header.size >= need ? t : nullptr;
    }
    // looked up until found (the service may load after this DLL), then kept; any thread
    const KilnPlayersApi* players() {
        const KilnPlayersApi* t = players_.load(std::memory_order_acquire);
        if (!t && (t = table<KilnPlayersApi>(KILN_PLAYERS_SERVICE, KILN_PLAYERS_VERSION, offsetof(KilnPlayersApi, get) + sizeof(void*))))
            players_.store(t, std::memory_order_release);
        return t;
    }
    const KilnSpawnApi* spawn_table() {
        const KilnSpawnApi* t = spawn_.load(std::memory_order_acquire);
        if (!t && (t = table<KilnSpawnApi>(KILN_SPAWN_SERVICE, KILN_SPAWN_VERSION, offsetof(KilnSpawnApi, entity_info) + sizeof(void*))))
            spawn_.store(t, std::memory_order_release);
        return t;
    }
    std::atomic<const KilnApi*> api_{nullptr};
    std::atomic<const KilnPlayersApi*> players_{nullptr};
    std::atomic<const KilnSpawnApi*> spawn_{nullptr};
};

// A binder's check of a key's stamp. A Players stamp is asked every time: a slot's next session keeps the entity id (and
// maybe its generation). A Spawn stamp is asked once per (entity, kiln.world generation) while it keeps matching: SpawnTime
// cannot change while the entity lives, and an id the game gives to another entity has another generation. A mismatch is
// always asked again (a tracker serial kiln.spawn finds later changes an entity's stamp). gen 0: not known, nothing kept.
// Any thread (a leaf mutex; `now` is called outside it).
class Checker {
public:
    template <class Now>
    bool matches(uint32_t e, uint32_t gen, uint64_t stamp, Now&& now) {
        const uint32_t p = place_of(stamp);
        if (p != kPlayers && p != kSpawn) return false;
        if (p == kSpawn && gen) {
            std::lock_guard l(mu_);
            auto it = ok_.find(e);
            if (it != ok_.end() && it->second.first == gen && it->second.second == stamp) return true;
        }
        uint64_t s = 0;
        if (!now(e, p, &s) || s != stamp) return false;
        if (p == kSpawn && gen) {
            std::lock_guard l(mu_);
            if (ok_.size() >= kMax && !ok_.count(e)) ok_.clear();  // bounded: forgotten matches are asked again
            ok_[e] = {gen, stamp};
        }
        return true;
    }
    void clear() {
        std::lock_guard l(mu_);
        ok_.clear();
    }

private:
    static constexpr size_t kMax = 16384;
    std::mutex mu_;
    std::unordered_map<uint32_t, std::pair<uint32_t, uint64_t>> ok_;
};

}  // namespace kiln::entitystamp
