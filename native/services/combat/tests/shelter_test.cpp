// SPDX-License-Identifier: MIT
// kiln.combat's shelter (shelter_core.h, kiln.combat.shelter): the villager guard's civilian path for player entities, on
// the host. The holds (refcounted per owner, ids that end once), which hits on a sheltered player land, which buffs the
// game's applyBuff gives one (an enemy's not, a trap's, her own, a pet's and the environment's yes), what the Pre scan
// clears in an enemy's aggro, the capability text; then the bits under threads (the hit hook reads while the tick holds and
// releases).
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <thread>
#include <unordered_map>
#include <vector>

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
// keen::FactionType's players' side as all 7 builds reflect it; since 0.2.0-dev.32.14 the DLL reads every faction the rules
// compare by name (combat.cpp on_ready, factions.h); the host test sets them as the builds have them
constexpr uint8_t kFactionPlayer = 7, kFactionAutomatedPlayer = 8, kFactionPlayerAlly = 11;

static kc::Factions reflected_factions() {
    kc::Factions f;
    f.player = kFactionPlayer, f.automated_player = kFactionAutomatedPlayer, f.player_ally = kFactionPlayerAlly;
    f.environment = kEnvironment, f.hit_all = kHitAll, f.hit_others = kHitOthers;
    return f;
}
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

// ---- buffs: the applyBuff attachment's decision over a fake program instance and a fake world ----
// The call: applyBuff(buffType, target, damage, item, lifetime) with the target in variable 3 (offset 0x20 of the data).
struct FakeCall {
    uint8_t layout[5 * kVarStride] = {};
    uint8_t data[0x40] = {};
    uint32_t args[5] = {0xFFFF0000u | 0, 0xFFFF0000u | 3, 0, 0, 0};
    explicit FakeCall(uint32_t target) {
        const uint16_t offs[5] = {0x00, 0x10, 0x14, 0x20, 0x30};  // variable i's offset in the data
        for (uint32_t i = 0; i < 5; ++i) std::memcpy(layout + i * kVarStride + kVarOffset, &offs[i], 2);
        std::memcpy(data + 0x20, &target, 4);
    }
    BuffCall call() const { return BuffCall{args, 5, layout, 5, data, sizeof data}; }
};

// The world as the attachment reads it: the applying impact (the iterator's entity), each entity's ImpactHierarchy root,
// its Faction, whether it has DynamicAggro; reads are counted.
struct FakeWorld {
    uint32_t self = 0;
    std::unordered_map<uint32_t, uint32_t> roots;
    std::unordered_map<uint32_t, uint8_t> factions;
    std::unordered_map<uint32_t, bool> brains;
    int reads = 0;
    uint32_t source() { ++reads; return self; }
    uint32_t root(uint32_t e) {
        ++reads;
        auto it = roots.find(e);
        return it == roots.end() ? 0 : it->second;
    }
    bool faction(uint32_t e, uint8_t* f) {
        ++reads;
        auto it = factions.find(e);
        if (it == factions.end()) return false;
        *f = it->second;
        return true;
    }
    bool brain(uint32_t e) { ++reads; return brains.count(e) && brains[e]; }
};

static void buffs_on_a_sheltered_player() {
    constexpr uint32_t kSwing = 2950, kPool = 2951, kOldPool = 2952, kGone = 2953, kLizardPool = 2954, kTrapShot = 2955,
                       kBarrelZone = 2956, kPad = 2957, kFire = 2958, kSpit = 2959, kOwn = 2960, kPetBite = 2961, kBobArrow = 2962;
    Holds h;
    uint64_t id = 0;
    h.add(kAdmin, kAlice, &id);
    const Bits& b = h.bits();
    FakeWorld w;
    w.roots = {{kSwing, kVukah}, {kPool, kVukah}, {kOldPool, kGone}, {kLizardPool, kGone}, {kTrapShot, kTrap}, {kSpit, kSpitter},
               {kOwn, kAlice}, {kPetBite, kWolf}, {kBobArrow, kBob}};
    w.factions = {{kVukah, kVukahFaction}, {kTrap, kHitAll}, {kBarrelZone, kHitAll}, {kFire, kEnvironment},
                  {kSpitter, kHitOthers}, {kWolf, kFactionPlayerAlly}, {kLizardPool, kSkeleton}, {kBob, kVukahFaction}};
    w.brains = {{kVukah, true}, {kSpitter, true}};
    const FakeCall alice(kAlice);
    auto run = [&](uint32_t self, const FakeCall& c, BuffSeen* seen = nullptr) {
        w.self = self;
        return buff_drops(c.call(), b, w, seen);
    };
    uint32_t t = 0;
    CHECK(buff_target(alice.call(), &t) && t == kAlice);
    // an enemy's debuff on her: its swing's impact (root the Vukah) poisons her: not applied
    BuffSeen seen;
    CHECK(run(kSwing, alice, &seen));
    CHECK(seen.target == kAlice && seen.source == kSwing && seen.root == kVukah && seen.judged == kVukah);
    // the acid pool it left (root the Vukah, the pool's own entity applies it every 0.48 s): not applied
    CHECK(run(kPool, alice));
    // a pool whose enemy is gone (its root has no Faction now): the pool's own Faction decides (a lizard's acid, Skeleton)
    CHECK(run(kLizardPool, alice, &seen) && seen.judged == kLizardPool);
    // ... and a pool with no Faction of its own then: nothing says it is an enemy's, it applies
    CHECK(!run(kOldPool, alice));
    // traps and hazards keep hurting: a wall trap's fireball (root the trap, HitAll, no brain), a fog barrel's zone (no
    // root, HitAll), a campfire's burn (Environment)
    CHECK(!run(kTrapShot, alice));
    CHECK(!run(kBarrelZone, alice));
    CHECK(!run(kFire, alice));
    // a plant spitter (HitOthers with an enemy's brain) is an enemy: not applied
    CHECK(run(kSpit, alice));
    // her own buffs (root her: food, a spell of hers), another player's (player against player is PlayerHostility's),
    // a pet's or ally's (the players' side): applied
    CHECK(!run(kOwn, alice));
    CHECK(!run(kBobArrow, alice));
    CHECK(!run(kPetBite, alice));
    // environmental effects with no creature behind them (a jump pad's zone: no root, no Faction): applied
    CHECK(!run(kPad, alice));
    // a program on her own entity (no root: the source is the target)
    CHECK(!run(kAlice, alice));
    // Bob is not sheltered: the Vukah's poison lands, and nothing but the target is read
    w.reads = 0;
    CHECK(!run(kSwing, FakeCall(kBob)) && w.reads == 0);
    // a creature is never sheltered
    CHECK(!run(kPetBite, FakeCall(kVukah)));
    // the target as the native reads it: not connected (the game answers 0x18), outside the layout or the data: the game's
    FakeCall bad(kAlice);
    bad.args[1] = 0;
    CHECK(!buff_target(bad.call(), &t) && !run(kSwing, bad));
    bad.args[1] = 0xFFFF0000u | 7;
    CHECK(!buff_target(bad.call(), &t) && !run(kSwing, bad));
    bad.args[1] = 0xFFFF0000u | 4;  // offset 0x30: 4 bytes still inside 0x40
    CHECK(buff_target(bad.call(), &t));
    const uint16_t far = 0x3e;
    std::memcpy(bad.layout + 4 * kVarStride + kVarOffset, &far, 2);
    CHECK(!buff_target(bad.call(), &t) && !run(kSwing, bad));
    BuffCall none = alice.call();
    none.argc = 1;
    CHECK(!buff_target(none, &t));
    // unsheltered: every buff applies, nothing is read
    h.release(id);
    w.reads = 0;
    CHECK(!run(kSwing, alice) && !run(kPool, alice) && w.reads == 0);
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

// ai.target step 4: the claims the binder's forget effects share, and the claims that ended (no write of their own)
static void claims() {
    Holds h;
    uint64_t a1 = 0, a2 = 0, b1 = 0, o1 = 0;
    h.add(kAdmin, kAlice, &a1);
    h.add(kOther, kAlice, &a2);  // two mods shelter Alice: one effect, both claims, neither the "first" owner
    h.add(kAdmin, kBob, &b1);
    auto snap = h.snapshot();
    CHECK(snap.size() == 2 && snap[0].player == kAlice && snap[1].player == kBob);
    CHECK(snap[0].claims.size() == 2 && snap[0].claims[0].hold == a1 && snap[0].claims[0].owner == kAdmin &&
          snap[0].claims[1].hold == a2 && snap[0].claims[1].owner == kOther);
    CHECK(snap[1].claims.size() == 1 && snap[1].claims[0].hold == b1);
    CHECK(h.take_ended().empty());
    // the snapshot is a copy: a release after it changes neither it nor anything it was handed to
    std::thread off([&] { h.release(a1); });  // a release on another thread (Kiln.Combat's Release: any thread)
    off.join();
    CHECK(snap[0].claims.size() == 2);
    auto ended = h.take_ended();
    CHECK(ended.size() == 1 && ended[0] == a1 && h.take_ended().empty());
    snap = h.snapshot();
    CHECK(snap.size() == 2 && snap[0].claims.size() == 1 && snap[0].claims[0].hold == a2 && h.bits().test(kAlice));
    // an id ends once: its second release queues nothing
    h.release(a1);
    CHECK(h.take_ended().empty());
    // an owner's removal ends each of its holds as a claim of its own; the other owner's claim on Alice stays
    h.add(kAdmin, kAlice, &o1);
    CHECK(h.release_owner(kAdmin) == 2);
    ended = h.take_ended();
    std::sort(ended.begin(), ended.end());
    CHECK(ended.size() == 2 && ended[0] == b1 && ended[1] == o1);
    snap = h.snapshot();
    CHECK(snap.size() == 1 && snap[0].player == kAlice && snap[0].claims.size() == 1 && snap[0].claims[0].owner == kOther);
    // a player leaving and the world's end end claims too
    CHECK(h.release_player(kAlice) == 1 && h.take_ended() == std::vector<uint64_t>{a2});
    uint64_t w1 = 0, w2 = 0;
    h.add(kAdmin, kAlice, &w1);
    h.add(kOther, kBob, &w2);
    CHECK(h.clear() == 2 && h.take_ended().size() == 2 && h.snapshot().empty());
}

// the scan's decision with a held target and an unrelated current target (the binder re-reads both when it runs)
static void aggro_decisions() {
    Holds h;
    uint64_t id = 0;
    h.add(kAdmin, kAlice, &id);
    const Bits& b = h.bits();
    // the Vukah targets Bob (not sheltered) with Alice noticed: her slot is asked for, Bob stays its target
    AggroPlan p = plan(enemy(kVukahFaction, kBob, {kAlice, kBob}), b);
    CHECK(p.any() && p.clear == 0b1 && !p.drop_target && !p.kept);
    // a held target (a preference or a pin: "never") is kept, her slots are still asked for
    AggroView held = enemy(kVukahFaction, kAlice, {0, kAlice});
    held.next_change = kHeldTarget;
    p = plan(held, b);
    CHECK(p.any() && p.clear == 0b10 && p.kept && !p.drop_target);
    // held, without a slot of hers: nothing to ask, only counted as kept
    AggroView only = enemy(kVukahFaction, kAlice, {kBob});
    only.next_change = kHeldTarget;
    p = plan(only, b);
    CHECK(!p.any() && p.kept);
}

// Since 0.2.0-dev.32.14 the factions are the build's, by name. One the build lacks: no rule can tell an enemy from the
// players' side, so the rules drop nothing and clear no aggro (shelter.cpp also takes no hold then, with the names).
static void factions_by_name() {
    Holds h;
    uint64_t id = 0;
    h.add(kAdmin, kAlice, &id);
    const Bits& b = h.bits();
    const HitFacts swing = hit(kAlice, kVukah, kVukah, -30, true, kVukahFaction);
    const AggroView fight = enemy(kVukahFaction, kAlice, {kAlice});
    CHECK(factions_known() && drops(swing, b) && plan(fight, b).any());
    // nothing read: every hit lands, no aggro is cleared, nothing is the players' side or a hazard
    kc::game_factions() = kc::Factions{};
    CHECK(!factions_known() && !drops(swing, b) && !plan(fight, b).any());
    for (int f = 0; f < 256; ++f) CHECK(!player_side(static_cast<uint8_t>(f)) && !hazard_faction(static_cast<uint8_t>(f)));
    CHECK(kc::factions_missing(kc::game_factions()) ==
          "keen::FactionType has no Player, AutomatedPlayer, PlayerAlly, Environment, HitAll, HitOthers on this build (kiln.types)");
    // one name lost (HitOthers) is enough: a trap's hit could otherwise be taken for a creature's
    kc::Factions lost = reflected_factions();
    lost.hit_others = -1;
    kc::game_factions() = lost;
    CHECK(!factions_known() && !drops(swing, b) && !drops(hit(kAlice, kTrap, kTrap, -40, true, kHitOthers), b) && !plan(fight, b).any());
    CHECK(kc::factions_missing(lost) == "keen::FactionType has no HitOthers on this build (kiln.types)");
    CHECK(kc::factions_missing(lost, true).empty());  // the players' side is all there
    // a build that renumbers the enum: the rules follow the names
    kc::Factions moved = reflected_factions();
    moved.player_ally = kVukahFaction, moved.hit_all = kSkeleton;
    kc::game_factions() = moved;
    CHECK(factions_known() && !drops(swing, b) && !plan(fight, b).any());  // 3 is the players' ally on that build
    CHECK(drops(hit(kAlice, kWolf, kWolf, -30, true, kFactionPlayerAlly), b));  // 11 is a creature faction there
    CHECK(needs_brain(hit(kAlice, kTrap, kTrap, -40, true, kSkeleton), b) && !drops(hit(kAlice, kTrap, kTrap, -40, true, kSkeleton), b));
    kc::game_factions() = reflected_factions();
    CHECK(factions_known() && drops(swing, b) && plan(fight, b).any());
    h.release(id);
}

static void texts() {
    CHECK(aggro_why(true, true, false).empty());
    CHECK(aggro_why(true, true, false, "").empty());
    CHECK(aggro_why(true, true, false, "gate:unmapped: no binder").find("ai.target binder") != std::string::npos);
    CHECK(aggro_why(true, false, false, "x").find("kiln.npcai is not loaded") != std::string::npos);
    CHECK(aggro_why(true, false, false).find("kiln.npcai is not loaded") != std::string::npos);
    CHECK(aggro_why(true, true, true).find("did not go in") != std::string::npos);
    CHECK(aggro_why(false, true, false).find("DynamicAggro") != std::string::npos);
    CHECK(row_text(true, 1, "") == "hits: true; aggro: true; buffs: true");
    CHECK(row_text(true, 0, "why") == "hits: true; aggro: false (why); buffs: true");
    CHECK(row_text(true, 1, "", "no abilities") == "hits: true; aggro: true; buffs: false (no abilities)");
    CHECK(row_text(true, -1, "").find("aggro: decided once a server world runs; buffs: true") != std::string::npos);
    CHECK(row_text(false, 1, "").find("combat.hits") != std::string::npos);
    CHECK(row_text(false, 0, "", "", "keen::FactionType has no HitOthers on this build (kiln.types)") ==
          "the shelter is off: keen::FactionType has no HitOthers on this build (kiln.types)");
    CHECK(buffs_why(true, true, true, true).empty());
    CHECK(buffs_why(false, true, true, true).find("combat.shelter.buffs") != std::string::npos);
    CHECK(buffs_why(true, false, true, true).find("arguments") != std::string::npos);
    CHECK(buffs_why(true, true, false, true).find("kiln.abilities") != std::string::npos);
    // attach false also when kiln.abilities is new enough but its natives hook is not in (native_counters' NATIVES flag):
    // every native_attach would answer UNAVAILABLE, so the row says so from the start, not at the first hold
    CHECK(buffs_why(true, true, false, true).find("natives are off") != std::string::npos);
    CHECK(buffs_why(true, true, true, false).find("rootImpactId") != std::string::npos);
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
    kc::game_factions() = reflected_factions();
    holds();
    hits_on_a_sheltered_player();
    buffs_on_a_sheltered_player();
    aggro();
    claims();
    aggro_decisions();
    factions_by_name();
    texts();
    threads();
    if (g_fail) {
        std::printf("shelter-test: %d of %d checks FAILED\n", g_fail, g_checks);
        return 1;
    }
    std::printf("shelter-test: %d checks passed\n", g_checks);
}
