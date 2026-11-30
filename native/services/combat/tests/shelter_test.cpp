// SPDX-License-Identifier: MIT
// kiln.combat's shelter (shelter_core.h, kiln.combat.shelter): the villager guard's civilian path for player entities, on
// the host. The holds (refcounted per owner, ids that end once), which hits on a sheltered player land, what the Pre scan
// clears in an enemy's aggro, the capability text; then the bits under threads (the hit hook reads while the tick holds and
// releases).
#include <cstdio>
#include <thread>

#include "../shelter_core.h"

using namespace kc::shelter;

static int g_fail = 0, g_checks = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            ++g_fail;                                                   \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

constexpr uint32_t kAlice = 1, kBob = 2, kVukah = 2023, kArrow = 2900, kBarrel = 2901, kWolf = 2050, kGunther = 2022, kProp = 3000,
                   kTrap = 3001, kSpitter = 3002, kAcid = 3003;
constexpr uint8_t kVukahFaction = 3, kHitAll = 1, kEnvironment = 0, kHitOthers = 9, kSkeleton = 10, kModFaction = 20;
constexpr uint64_t kAdmin = 77, kOther = 78;

static HitFacts hit(uint32_t target, uint32_t attacker, uint32_t source, int32_t change, bool known, uint8_t faction) {
    HitFacts f;
    f.target = f.part = target, f.attacker = attacker, f.source = source, f.change = change;
    f.faction_known = known, f.faction = faction;
    return f;
}

static void holds() {
    Holds h;
    uint64_t a = 0, b = 0, c = 0;
    CHECK(!h.bits().test(kAlice) && h.bits().count() == 0);
    CHECK(h.add(kAdmin, kAlice, &a) == Holds::Add::Ok && a != 0);
    CHECK(h.bits().test(kAlice) && h.bits().count() == 1 && h.refs(kAlice) == 1);
    // a second hold of the same owner, and one of another owner: three holds, one sheltered player
    CHECK(h.add(kAdmin, kAlice, &b) == Holds::Add::Ok && b != a);
    CHECK(h.add(kOther, kAlice, &c) == Holds::Add::Ok && c != b);
    CHECK(h.refs(kAlice) == 3 && h.bits().count() == 1 && h.holds() == 3);
    // each release ends one; the player stays sheltered while any is left
    CHECK(h.release(a) && h.bits().test(kAlice));
    CHECK(!h.release(a) && h.refs(kAlice) == 2);  // an ended id: nothing happens
    CHECK(!h.release(0) && !h.release(999999));
    // the owner's unload ends its holds, the other owner's stays
    CHECK(h.release_owner(kAdmin) == 1 && h.bits().test(kAlice) && h.refs(kAlice) == 1);
    CHECK(!h.release(b));  // ended by the unload: a late Dispose changes nothing
    CHECK(h.release(c) && !h.bits().test(kAlice) && h.bits().count() == 0);
    // not a player: refused, nothing changes
    uint64_t x = 5;
    CHECK(h.add(kAdmin, 0, &x) == Holds::Add::NotPlayer && x == 5);
    CHECK(h.add(kAdmin, 1024, &x) == Holds::Add::NotPlayer && h.add(kAdmin, kVukah, &x) == Holds::Add::NotPlayer);
    CHECK(h.add(kAdmin, kMaxPlayer, &x) == Holds::Add::Ok && h.bits().test(kMaxPlayer));
    // the player leaves: every hold on them ends; an id from before never ends a hold made after they came back
    uint64_t old = 0, fresh = 0;
    CHECK(h.add(kAdmin, kBob, &old) == Holds::Add::Ok && h.add(kOther, kBob, &x) == Holds::Add::Ok);
    CHECK(h.release_player(kBob) == 2 && !h.bits().test(kBob));
    CHECK(h.add(kAdmin, kBob, &fresh) == Holds::Add::Ok && fresh != old);
    CHECK(!h.release(old) && h.bits().test(kBob));
    // the list, ascending
    uint32_t out[4] = {};
    CHECK(h.bits().list(out, 4) == 2 && out[0] == kBob && out[1] == kMaxPlayer);
    CHECK(h.bits().list(nullptr, 0) == 2);
    CHECK(h.bits().list(out, 1) == 2 && out[0] == kBob);
    // the world stops: all of them
    CHECK(h.clear() == 2 && h.holds() == 0 && h.bits().count() == 0 && !h.bits().test(kBob));
    // the cap
    Holds full;
    for (size_t i = 0; i < Holds::kMax; ++i) {
        uint64_t id = 0;
        if (full.add(kAdmin, 1 + static_cast<uint32_t>(i % 16), &id) != Holds::Add::Ok) {
            CHECK(false);
            break;
        }
    }
    CHECK(full.add(kAdmin, kAlice, &x) == Holds::Add::Full && full.holds() == Holds::kMax && full.bits().count() == 16);
}

static void hits_on_a_sheltered_player() {
    Holds h;
    uint64_t id = 0;
    h.add(kAdmin, kAlice, &id);
    const Bits& b = h.bits();
    // an enemy's swing: root source the Vukah
    CHECK(drops(hit(kAlice, kVukah, kVukah, -30, true, kVukahFaction), b));
    // its projectile: the arrow is the direct source, the Vukah the root
    CHECK(drops(hit(kAlice, kVukah, kArrow, -30, true, kVukahFaction), b));
    // an enemy's area hit without a root: the zone's own creature faction decides (a boss's acid pool, Skeleton)
    CHECK(drops(hit(kAlice, 0, kAcid, -50, true, kSkeleton), b));
    CHECK(!needs_brain(hit(kAlice, 0, kAcid, -50, true, kSkeleton), b));
    // a mod creature of a faction of its own (above the game's 15) is a creature too
    CHECK(drops(hit(kAlice, kVukah, kVukah, -30, true, kModFaction), b));
    // traps and hazards are no creatures: their factions (HitAll, HitOthers, Environment) land unless that source has an
    // enemy's brain (DynamicAggro); a spike trap's own hit, a trap's fireball, a barrel's explosion without a root
    for (uint8_t f : {kHitAll, kHitOthers, kEnvironment}) {
        CHECK(needs_brain(hit(kAlice, kTrap, kTrap, -40, true, f), b));
        CHECK(!drops(hit(kAlice, kTrap, kTrap, -40, true, f), b));
        CHECK(!drops(hit(kAlice, kTrap, kArrow, -40, true, f), b));
        CHECK(!drops(hit(kAlice, 0, kBarrel, -50, true, f), b));
    }
    // a creature of one of those factions with an enemy's brain (the HitOthers plant spitters): an enemy, dropped
    HitFacts spit = hit(kAlice, kSpitter, kArrow, -25, true, kHitOthers);
    spit.brain = true;
    CHECK(drops(spit, b));
    spit.faction = kHitAll;
    CHECK(drops(spit, b));
    // the brain is read for hazard factions only, and never for the players' side
    CHECK(!needs_brain(hit(kAlice, kVukah, kVukah, -30, true, kVukahFaction), b));
    CHECK(!needs_brain(hit(kAlice, kWolf, kWolf, -30, true, kFactionPlayerAlly), b));
    CHECK(!needs_brain(hit(kAlice, kTrap, kTrap, -30, false, 0), b));
    // a push or stagger without damage neither, and a hit on the part he landed on (root target someone else) too
    CHECK(drops(hit(kAlice, kVukah, kVukah, 0, true, kVukahFaction), b));
    HitFacts part = hit(kAlice, kVukah, kVukah, -10, true, kVukahFaction);
    part.target = 4000;
    CHECK(drops(part, b));
    // heals land
    CHECK(!drops(hit(kAlice, kVukah, kVukah, 40, true, kVukahFaction), b));
    // a player's hit is player-against-player's business (kiln.combat.hostility), whoever's faction the read says
    CHECK(!drops(hit(kAlice, kBob, kBob, -30, true, kVukahFaction), b));
    CHECK(!needs_faction(hit(kAlice, kBob, kArrow, -30, false, 0), b));
    // pets, allies, villagers (the players' side) are unchanged; so is his own hit, and a hit with no creature behind it
    CHECK(!drops(hit(kAlice, kWolf, kWolf, -30, true, kFactionPlayerAlly), b));
    CHECK(!drops(hit(kAlice, kGunther, kGunther, -30, true, kFactionPlayer), b));
    CHECK(!drops(hit(kAlice, kGunther, kGunther, -30, true, kFactionAutomatedPlayer), b));
    CHECK(!drops(hit(kAlice, kAlice, kArrow, -30, true, kVukahFaction), b));
    CHECK(!drops(hit(kAlice, 0, 0, -30, true, kVukahFaction), b));
    CHECK(!needs_faction(hit(kAlice, 0, 0, -30, false, 0), b));
    // an attacker without a Faction (a prop): not a creature, the hit lands
    CHECK(needs_faction(hit(kAlice, kProp, kProp, -30, false, 0), b));
    CHECK(!drops(hit(kAlice, kProp, kProp, -30, false, 0), b));
    // Bob is not sheltered: the Vukah's hit lands, and no faction is read for it
    CHECK(!needs_faction(hit(kBob, kVukah, kVukah, -30, false, 0), b));
    CHECK(!drops(hit(kBob, kVukah, kVukah, -30, true, kVukahFaction), b));
    // a creature is never sheltered: hits on the Vukah are the game's
    CHECK(!drops(hit(kVukah, kWolf, kWolf, -30, true, kFactionPlayerAlly), b));
    // unsheltered again: the same swing lands
    h.release(id);
    CHECK(!needs_faction(hit(kAlice, kVukah, kVukah, -30, true, kVukahFaction), b));
    CHECK(!drops(hit(kAlice, kVukah, kVukah, -30, true, kVukahFaction), b));
}

static AggroView enemy(uint8_t faction, uint32_t target, std::initializer_list<uint32_t> slots) {
    AggroView v;
    v.faction_known = true, v.faction = faction, v.target = target;
    uint32_t i = 0;
    for (uint32_t s : slots) v.slots[i++] = s;
    return v;
}

static void aggro() {
    Holds h;
    uint64_t id = 0;
    // nothing sheltered: nothing to do
    CHECK(!plan(enemy(kVukahFaction, kAlice, {kAlice, kBob}), h.bits()).any());
    h.add(kAdmin, kAlice, &id);
    const Bits& b = h.bits();
    // the Vukah fights Alice with Bob noticed: Alice's slot goes, so does the target; Bob's stays
    AggroPlan p = plan(enemy(kVukahFaction, kAlice, {kBob, kAlice, 0, kGunther}), b);
    CHECK(p.clear == 0b10 && p.drop_target && !p.kept);
    // Alice only noticed, the target is Bob: her slot goes, the target stays
    p = plan(enemy(kVukahFaction, kBob, {kBob, 0, 0, 0, 0, kAlice}), b);
    CHECK(p.clear == 0b100000 && !p.drop_target);
    // a target without a slot (a fresh AddThreatTargetEvent) is let go too
    p = plan(enemy(kVukahFaction, kAlice, {}), b);
    CHECK(p.clear == 0 && p.drop_target);
    // a mod holds the target (target_prefer: next change "never"): kept, her slots still go
    AggroView held = enemy(kVukahFaction, kAlice, {kAlice});
    held.next_change = kHeldTarget;
    p = plan(held, b);
    CHECK(p.clear == 1 && !p.drop_target && p.kept);
    // the players' side and a creature whose faction did not read: never touched
    CHECK(!plan(enemy(kFactionPlayerAlly, kAlice, {kAlice}), b).any());
    CHECK(!plan(enemy(kFactionPlayer, kAlice, {kAlice}), b).any());
    AggroView unknown = enemy(kVukahFaction, kAlice, {kAlice});
    unknown.faction_known = false;
    CHECK(!plan(unknown, b).any());
    // an enemy with nothing of hers
    CHECK(!plan(enemy(kVukahFaction, kBob, {kBob, kGunther}), b).any());
    // the scan reads the Faction only for an enemy that names her: a slot or the target; never for one that does not, and
    // plan() would do nothing for that one whatever its faction
    CHECK(names_sheltered(enemy(kVukahFaction, kBob, {kBob, 0, 0, 0, 0, kAlice}), b));
    CHECK(names_sheltered(enemy(kVukahFaction, kAlice, {}), b));
    CHECK(names_sheltered(held, b));
    for (uint8_t f : {kVukahFaction, kFactionPlayerAlly, kHitAll}) {
        AggroView none = enemy(f, kBob, {kBob, kGunther, 0, 0, 0, 3000});
        CHECK(!names_sheltered(none, b));
        none.faction_known = false;  // not read
        CHECK(!names_sheltered(none, b) && !plan(enemy(f, kBob, {kBob, kGunther}), b).any());
    }
    h.release(id);
    CHECK(!names_sheltered(enemy(kVukahFaction, kAlice, {kAlice}), b));
}

static void texts() {
    CHECK(aggro_why(true, true, false).empty());
    CHECK(aggro_why(true, false, false).find("kiln.npcai is not loaded") != std::string::npos);
    CHECK(aggro_why(true, true, true).find("did not go in") != std::string::npos);
    CHECK(aggro_why(false, true, false).find("DynamicAggro") != std::string::npos);
    CHECK(row_text(true, 1, "") == "hits: true; aggro: true");
    CHECK(row_text(true, 0, "why") == "hits: true; aggro: false (why)");
    CHECK(row_text(true, -1, "").find("aggro: decided once a server world runs") != std::string::npos);
    CHECK(row_text(false, 1, "").find("combat.hits") != std::string::npos);
}

// The hit hook tests bits on workers while the tick adds and releases holds: no torn word, the count matches the end.
static void threads() {
    Holds h;
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> seen{0};
    std::atomic<bool> too_many{false};  // its own flag: seen grows with every pass of the worker (it only keeps the reads)
    std::thread worker([&] {
        while (!stop.load()) {
            for (uint32_t e = 1; e <= 16; ++e) seen.fetch_add(h.bits().test(e) ? 1 : 0, std::memory_order_relaxed);
            uint32_t out[16];
            const uint32_t n = h.bits().list(out, 16);
            if (n > 16) too_many.store(true);  // never more than 16 are ever sheltered here
        }
    });
    std::vector<uint64_t> ids;
    for (uint32_t i = 0; i < 20000; ++i) {
        uint64_t id = 0;
        if (h.add(i & 1 ? kAdmin : kOther, 1 + i % 16, &id) == Holds::Add::Ok) ids.push_back(id);
        if (ids.size() > 8) {
            h.release(ids.front());
            ids.erase(ids.begin());
        }
        if (i % 1000 == 999) h.release_owner(kOther);
    }
    stop = true;
    worker.join();
    CHECK(!too_many.load());
    h.clear();
    CHECK(h.bits().count() == 0 && h.holds() == 0);
}

int main() {
    holds();
    hits_on_a_sheltered_player();
    aggro();
    texts();
    threads();
    if (g_fail) {
        std::printf("shelter-test: %d of %d checks FAILED\n", g_fail, g_checks);
        return 1;
    }
    std::printf("shelter-test: %d checks passed\n", g_checks);
}
