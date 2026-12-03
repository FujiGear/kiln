// SPDX-License-Identifier: MIT
// kiln.combat's villager guard (villager_guard.h, since 0.2.0-dev.31.33), on the host: which hits on and by a villager with
// a combat body land, the lethal hit's clamp at 1 health, the records and downings, the floors. Then the same table under
// threads (a worker records downings while the tick sets modes).
#include <cstdio>
#include <thread>

#include "../villager_guard.h"

using namespace kc::vguard;

static int g_fail = 0, g_checks = 0;
#define CHECK(cond)                                                     \
    do {                                                                \
        ++g_checks;                                                     \
        if (!(cond)) {                                                  \
            ++g_fail;                                                   \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                               \
    } while (0)

constexpr uint32_t kGunther = 2022, kVukah = 2023, kPlayer = 1, kSkeleton = 2100, kHannah = 2024;
constexpr uint8_t kVukahFaction = 3;
// keen::FactionType's players' side as all 7 builds reflect it; since 0.2.0-dev.32.14 the DLL reads it by name (combat.cpp
// on_ready, factions.h); the host test sets it as the builds have it
constexpr uint8_t kFactionPlayer = 7, kFactionAutomatedPlayer = 8, kFactionPlayerAlly = 11;

static kc::Factions reflected_factions() {
    kc::Factions f;
    f.player = kFactionPlayer, f.automated_player = kFactionAutomatedPlayer, f.player_ally = kFactionPlayerAlly;
    f.environment = 0, f.hit_all = 1, f.hit_others = 9;
    return f;
}

static Facts on_villager(int32_t health, int32_t change, uint8_t mode, uint32_t flags) {
    Facts f;
    f.target_villager = true, f.target = kGunther, f.target_faction_known = true, f.target_faction = kFactionPlayer;
    f.health = health, f.change = change, f.mode = mode, f.flags = flags;
    return f;
}

static void hits_on_him() {
    int32_t c = 99;
    // a civilian (no record): nothing lands, whoever hits
    CHECK(decide(on_villager(119, -30, kCivilian, 0), &c) == Verdict::DropOnVillager);
    CHECK(decide(on_villager(119, -30, kCivilian, kTargetable), &c) == Verdict::DropOnVillager);
    CHECK(decide(on_villager(119, 0, kCivilian, 0), &c) == Verdict::DropOnVillager);  // a push or stagger without damage neither
    // fighting but not targetable: nothing lands
    CHECK(decide(on_villager(119, -30, kFighting, 0), &c) == Verdict::DropOnVillager);
    // fighting and targetable: a hit that leaves him alive lands as it is
    CHECK(decide(on_villager(119, -30, kFighting, kTargetable), &c) == Verdict::Pass);
    CHECK(decide(on_villager(31, -30, kFighting, kTargetable), &c) == Verdict::Pass);  // 1 left
    // a lethal one leaves him at 1 health
    c = 99;
    CHECK(decide(on_villager(30, -30, kFighting, kTargetable), &c) == Verdict::Clamp && c == -29);
    CHECK(decide(on_villager(119, -5000, kFighting, kTargetable), &c) == Verdict::Clamp && c == -118);
    CHECK(decide(on_villager(1, -30, kFighting, kTargetable), &c) == Verdict::Clamp && c == 0);   // at 1: no damage, still downed
    CHECK(decide(on_villager(0, -30, kFighting, kTargetable), &c) == Verdict::Clamp && c == 0);   // never below
    // downed: nothing lands
    CHECK(decide(on_villager(1, -30, kDowned, kTargetable), &c) == Verdict::DropOnVillager);
    // heals always land
    CHECK(decide(on_villager(30, 40, kCivilian, 0), &c) == Verdict::Pass);
    CHECK(decide(on_villager(1, 40, kDowned, 0), &c) == Verdict::Pass);
    // without kiln.decisions' death guard (the backstop) nothing lands on him, not even while he fights and is targetable
    Facts unguarded = on_villager(119, -30, kFighting, kTargetable);
    unguarded.backstop = false;
    CHECK(decide(unguarded, &c) == Verdict::DropOnVillager);
    unguarded.change = 40;
    CHECK(decide(unguarded, &c) == Verdict::Pass);  // a heal still does
    // not a villager: the guard has nothing to say
    Facts vukah;
    vukah.target = kVukah, vukah.target_faction_known = true, vukah.target_faction = kVukahFaction, vukah.health = 10, vukah.change = -500;
    CHECK(decide(vukah, &c) == Verdict::Pass);
}

static void hits_by_him() {
    int32_t c = 0;
    Facts f;
    f.attacker_villager = true, f.change = -40;
    // on a Vukah: lands
    f.target = kVukah, f.target_faction_known = true, f.target_faction = kVukahFaction;
    CHECK(decide(f, &c) == Verdict::Pass);
    // on a player (by id, whatever the faction read says), on the players' side, on another villager: never
    f.target = kPlayer, f.target_faction = kVukahFaction;
    CHECK(decide(f, &c) == Verdict::DropByVillager);
    f.target = kPlayer, f.target_faction_known = false;
    CHECK(decide(f, &c) == Verdict::DropByVillager);
    f.target = kSkeleton, f.target_faction_known = true, f.target_faction = kFactionPlayerAlly;
    CHECK(decide(f, &c) == Verdict::DropByVillager);
    f.target_faction = kFactionAutomatedPlayer;
    CHECK(decide(f, &c) == Verdict::DropByVillager);
    Facts other = on_villager(119, -40, kFighting, kTargetable);
    other.target = kHannah, other.attacker_villager = true;
    CHECK(decide(other, &c) == Verdict::DropByVillager);
    // a zero-damage hit (a push) on a player neither; a heal of a player lands
    f.target = kPlayer, f.target_faction = kFactionPlayer, f.change = 0;
    CHECK(decide(f, &c) == Verdict::DropByVillager);
    f.change = 25;
    CHECK(decide(f, &c) == Verdict::Pass);
    // the faction unknown and not a player id: the hit lands (the target is not shown to be of the players' side)
    f.target = kVukah, f.target_faction_known = false, f.change = -40;
    CHECK(decide(f, &c) == Verdict::Pass);
    // a downed villager's hits land nowhere, on a Vukah neither; up again (fighting), they do
    f.target_faction_known = true, f.target_faction = kVukahFaction, f.attacker_mode = kDowned;
    CHECK(decide(f, &c) == Verdict::DropByVillager);
    f.change = 0;
    CHECK(decide(f, &c) == Verdict::DropByVillager);
    f.change = -40, f.attacker_mode = kFighting;
    CHECK(decide(f, &c) == Verdict::Pass);
}

// Since 0.2.0-dev.32.14 the players' side is the build's, by name. Without it the guard is off (combat.cpp: its row says
// which names are missing) and the rule here tells nothing by faction: a player id still is the players' side.
static void factions_by_name() {
    int32_t c = 0;
    Facts f;
    f.attacker_villager = true, f.change = -40, f.target = kSkeleton, f.target_faction_known = true, f.target_faction = kFactionPlayerAlly;
    CHECK(decide(f, &c) == Verdict::DropByVillager);
    kc::game_factions() = kc::Factions{};
    CHECK(!kc::game_factions().players_known());
    for (int x = 0; x < 256; ++x) CHECK(!player_side(static_cast<uint8_t>(x)));
    CHECK(decide(f, &c) == Verdict::Pass);
    f.target = kPlayer;
    CHECK(decide(f, &c) == Verdict::DropByVillager);
    CHECK(kc::factions_missing(kc::game_factions(), true) ==
          "keen::FactionType has no Player, AutomatedPlayer, PlayerAlly on this build (kiln.types)");
    // a build that renumbers the enum: the rule follows the names
    kc::Factions moved = reflected_factions();
    moved.player_ally = 12;
    kc::game_factions() = moved;
    f.target = kSkeleton, f.target_faction = 12;
    CHECK(decide(f, &c) == Verdict::DropByVillager);
    f.target_faction = kFactionPlayerAlly;
    CHECK(decide(f, &c) == Verdict::Pass);
    kc::game_factions() = reflected_factions();
    CHECK(decide(f, &c) == Verdict::DropByVillager);
}

static void backstop() {
    // set and both rows fine; events.death pending while its hook goes in at the next safe Pre
    CHECK(backstop_live(true, true, kCapAvailable, true, kCapAvailable));
    CHECK(backstop_live(true, true, kCapAvailable, true, kCapPending));
    CHECK(backstop_live(true, true, kCapAvailable, false, 0));
    // refused (kiln.decisions said why), lowered by a fault or a refused hook, or no row: not
    CHECK(!backstop_live(false, true, kCapAvailable, true, kCapAvailable));
    CHECK(!backstop_live(true, true, kCapUnavailable, true, kCapAvailable));
    CHECK(!backstop_live(true, true, kCapAvailable, true, kCapUnavailable));
    CHECK(!backstop_live(true, false, 0, true, kCapAvailable));
    // set_mode: Fighting only with it; civilian and downed always
    CHECK(may_set(kFighting, true) && !may_set(kFighting, false));
    CHECK(may_set(kCivilian, false) && may_set(kDowned, false));
    // the Pre floor's villagers: records, skipped deaths and every body found, once each
    const std::vector<uint32_t> all = floor_targets({kGunther, kHannah}, {kHannah, 9}, {kGunther, 7, 7});
    CHECK((all == std::vector<uint32_t>{7, 9, kGunther, kHannah}));
    CHECK(floor_targets({}, {}, {}).empty());
}

static void records() {
    Table t;
    uint32_t flags = 7;
    CHECK(t.mode(kGunther, &flags) == kCivilian && flags == 0);  // no record: a civilian
    CHECK(t.set(kGunther, kFighting, kTargetable) && t.mode(kGunther, &flags) == kFighting && flags == kTargetable);
    CHECK(t.size() == 1);
    t.downed({kGunther, kVukah, 30, 29, 1, 500});
    CHECK(t.mode(kGunther, &flags) == kDowned && flags == kTargetable);  // downed at once: the next hit in the same step is dropped
    Downed out[4];
    CHECK(t.read(out, 4) == 1 && out[0].entity == kGunther && out[0].attacker == kVukah && out[0].health_after == 1 && out[0].step == 500);
    CHECK(t.read(out, 4) == 0);  // read once
    // a downing of a villager without a record (the hook's view raced a set): he gets a record, Downed
    t.downed({kHannah, kVukah, 5, 4, 1, 501});
    CHECK(t.mode(kHannah, nullptr) == kDowned && t.size() == 2);
    // civilian without flags drops the record
    CHECK(t.set(kGunther, kCivilian, 0) && t.mode(kGunther, nullptr) == kCivilian && t.size() == 1);
    // the cap: a civilian needs no record, so a full table still takes civilians
    Table full;
    for (uint32_t e = 1; e <= Table::kMaxRecords; ++e) CHECK(full.set(10000 + e, kFighting, kTargetable) || e > Table::kMaxRecords);
    CHECK(!full.set(1, kFighting, kTargetable) && full.set(1, kCivilian, 0));
    // downings past the cap are counted, not kept
    Table many;
    for (size_t i = 0; i < Table::kMaxDowned + 5; ++i) many.downed({static_cast<uint32_t>(3000 + i), 0, 1, 0, 1, 1});
    CHECK(many.lost() == 5);
    std::vector<Downed> all(Table::kMaxDowned + 5);
    CHECK(many.read(all.data(), all.size()) == Table::kMaxDowned);
    t.clear();
    CHECK(t.size() == 0 && t.read(out, 4) == 0);
}

static void floors() {
    CHECK(floor_of(0, 119) == 1 && floor_of(-5, 119) == 1);
    CHECK(floor_of(1, 119) == 0 && floor_of(60, 119) == 0);
    CHECK(floor_of(0, 0) == 0);  // no positive maximum: nothing to write
    CHECK(set_floor(0, 119) == 1 && set_floor(-3, 119) == 1 && set_floor(50, 119) == 50 && set_floor(0, 0) == 0);
}

// The tick sets modes while a worker records downings and reads them: no torn record, nothing lost below the cap.
static void threads() {
    Table t;
    std::thread worker([&] {
        for (uint32_t i = 0; i < 20000; ++i) {
            uint32_t flags = 0;
            const uint8_t m = t.mode(kGunther + (i % 8), &flags);
            if (m == kFighting) t.downed({kGunther + (i % 8), kVukah, 2, 1, 1, i});
        }
    });
    size_t read = 0;
    Downed buf[64];
    for (uint32_t i = 0; i < 20000; ++i) {
        t.set(kGunther + (i % 8), (i & 1) ? kFighting : kCivilian, (i & 1) ? kTargetable : 0);
        read += t.read(buf, 64);
    }
    worker.join();
    read += t.read(buf, 64);
    CHECK(t.lost() == 0 || read >= Table::kMaxDowned);
}

int main() {
    kc::game_factions() = reflected_factions();
    hits_on_him();
    hits_by_him();
    records();
    floors();
    backstop();
    factions_by_name();
    threads();
    if (g_fail) {
        std::printf("guard-test: %d of %d checks FAILED\n", g_fail, g_checks);
        return 1;
    }
    std::printf("guard-test: %d checks passed\n", g_checks);
}
