// SPDX-License-Identifier: MIT
// kiln.combat max health (since 0.2.0-dev.32.11), host test (no game, no Wine): where the game keeps the modifier of a
// maximum (the attribute resource's <root>_Max_Base + <root>_Max_Adder, the max formula that adds them), the per-entity
// book of raises (owners, the highest "at least", Kiln's own share of the Adder slot) and the plan each Pre carries out:
// raise to at least, never lower, follow the natural maximum, give back the share on release, put the current value back
// at its share after the game's enemy scaling re-based it, and forget an entity that is not the one raised.
// With KILN_ATTR_RESOURCE (the raw keen::AttributeContainerResource, run.sh / max_health_test.sh extract it with tools/kfc)
// the slots are also resolved from the real resource. Evidence: docs/re/combat.md "Maximum health".
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "../attr_table.h"
#include "../max_health_core.h"
#include "services/kiln_combat.h"

static int g_fail = 0, g_pass = 0;
#define CHECK(cond, ...)                                                \
    do {                                                                \
        if (!(cond)) {                                                  \
            ++g_fail;                                                   \
            std::printf("FAIL %s:%d: %s: ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                                   \
            std::printf("\n");                                          \
        } else {                                                        \
            ++g_pass;                                                   \
        }                                                               \
    } while (0)

// ---------------------------------------------------------------- ABI (append-only) ----------------------------------
static_assert(offsetof(KilnCombatApi, attribute_add_by) == 152);  // the last member before this lane
static_assert(offsetof(KilnCombatApi, max_health_raise) == 160 && offsetof(KilnCombatApi, max_health_release) == 168 &&
              offsetof(KilnCombatApi, max_health_get) == 176 && sizeof(KilnCombatApi) == 184);
static_assert(offsetof(KilnMaxHealth, size) == 0 && offsetof(KilnMaxHealth, refusal) == 4 && offsetof(KilnMaxHealth, current) == 8 &&
              offsetof(KilnMaxHealth, max) == 12 && offsetof(KilnMaxHealth, natural) == 16 && offsetof(KilnMaxHealth, bonus) == 20 &&
              offsetof(KilnMaxHealth, target) == 24 && offsetof(KilnMaxHealth, own_target) == 28 && sizeof(KilnMaxHealth) == 32);
static_assert(KILN_MAX_HEALTH_REFUSAL_NONE == 0 && KILN_MAX_HEALTH_REFUSAL_NO_HEALTH == 1 && KILN_MAX_HEALTH_REFUSAL_PLAYER == 2 &&
              KILN_MAX_HEALTH_REFUSAL_VALUE == 3 && KILN_MAX_HEALTH_REFUSAL_UNAVAILABLE == 4 && KILN_MAX_HEALTH_REFUSAL_FULL == 5 &&
              KILN_MAX_HEALTH_REFUSAL_NO_WORLD == 6);
static_assert(KILN_MAX_HEALTH_TARGET_MAX == 1000000000 && kc::maxhp::kMaxTarget == KILN_MAX_HEALTH_TARGET_MAX);

namespace {
using kc::attr::Layout;
uint32_t cmd(uint32_t op, uint32_t arg) { return op << 16 | (arg & 0xFFFF); }

// The Health group as server 27054986's resource has it (docs/re/combat.md "Maximum health").
kc::attr::Pair health_pair(std::vector<uint32_t> max_formula, bool with_adder = true, bool with_base = true) {
    kc::attr::Pair p;
    p.kind = 1;
    p.root = "Health";
    p.attrs = {{"Health", 0x8EB84995},
               {"Health_Min", 0x80ABBEB8},
               {with_base ? "Health_Max_Base" : "Health_Base", 0x59185EF5},
               {with_adder ? "Health_Max_Adder" : "Health_Adder", 0x8BC688F7},
               {"Health_RechargeTimeout", 0x95DA4F21},
               {"Health_RechargeRampup", 0x4C1DAA74},
               {"Health_Recharge", 0xDEE8D7AC},
               {"Health_Max", 0xDC8358BE}};
    p.root_id = p.cur_id = 0x8EB84995;
    p.min_slot = 1, p.min_id = 0x80ABBEB8;
    p.max_slot = 7, p.max_id = 0xDC8358BE;
    p.max_formula = std::move(max_formula);
    return p;
}
const Layout L;
// [LoadRef 0, Load 1, Load 7, Load 2, Load 3, Add, ScaleToNewMax]
const std::vector<uint32_t> kGameMax = {cmd(3, 0), cmd(2, 1), cmd(2, 7), cmd(2, 2), cmd(2, 3), cmd(6, 0xFFFF), cmd(13, 0xFFFF)};

void slots() {
    std::string why;
    kc::attr::MaxBonus mb;
    CHECK(kc::attr::resolve_max_bonus(health_pair(kGameMax), L, &mb, &why), "the game's Health max: %s", why.c_str());
    CHECK(mb.base_slot == 2 && mb.adder_slot == 3 && mb.base_id == 0x59185EF5 && mb.adder_id == 0x8BC688F7 && mb.keeps_share,
          "base %d adder %d keeps share %d", mb.base_slot, mb.adder_slot, mb.keeps_share);
    // the plain sum (no rescale of the current value) and the other order
    CHECK(kc::attr::resolve_max_bonus(health_pair({cmd(2, 2), cmd(2, 3), cmd(6, 0xFFFF)}), L, &mb, &why) && !mb.keeps_share, "%s", why.c_str());
    CHECK(kc::attr::resolve_max_bonus(health_pair({cmd(2, 3), cmd(2, 2), cmd(6, 0xFFFF)}), L, &mb, &why) && mb.adder_slot == 3, "%s", why.c_str());
    // anything else turns max health off, with a reason
    struct Bad {
        const char* what;
        kc::attr::Pair p;
    };
    const Bad bad[] = {
        {"no _Max_Adder", health_pair(kGameMax, false)},
        {"no _Max_Base", health_pair(kGameMax, true, false)},
        {"no formula", health_pair({})},
        {"a multiplied adder", health_pair({cmd(2, 2), cmd(2, 3), cmd(8, 0xFFFF)})},
        {"the adder scaled after the add", health_pair({cmd(2, 2), cmd(2, 3), cmd(6, 0xFFFF), cmd(2, 4), cmd(8, 0xFFFF)})},
        {"another slot added", health_pair({cmd(2, 2), cmd(2, 4), cmd(6, 0xFFFF)})},
        {"the adder clamped", health_pair({cmd(2, 2), cmd(2, 3), cmd(6, 0xFFFF), cmd(2, 1), cmd(2, 4), cmd(12, 0xFFFF)})},
        {"a rescale of another value", health_pair({cmd(3, 4), cmd(2, 1), cmd(2, 7), cmd(2, 2), cmd(2, 3), cmd(6, 0xFFFF), cmd(13, 0xFFFF)})},
    };
    for (const Bad& b : bad) {
        why.clear();
        CHECK(!kc::attr::resolve_max_bonus(b.p, L, &mb, &why) && !why.empty(), "%s must be refused", b.what);
    }
    Layout unknown_ops;
    unknown_ops.max_ops_known = false;
    CHECK(!kc::attr::resolve_max_bonus(health_pair(kGameMax), unknown_ops, &mb, &why), "AttributeOps without Add/LoadRef/ScaleToNewMax");
}

// The real resource: the same slots, and resolve_pair keeps the max formula.
void real(const std::vector<uint8_t>& bytes) {
    std::vector<kc::attr::Group> groups;
    std::string why;
    CHECK(kc::attr::parse_container(bytes.data(), bytes.size(), L, &groups, &why), "%s", why.c_str());
    kc::attr::Pair p;
    CHECK(kc::attr::resolve_pair(groups, kc::attr::kKinds[0], L, &p, &why), "%s", why.c_str());
    CHECK(p.max_formula == kGameMax, "the real Health_Max formula (%zu commands)", p.max_formula.size());
    kc::attr::MaxBonus mb;
    CHECK(kc::attr::resolve_max_bonus(p, L, &mb, &why), "real: %s", why.c_str());
    CHECK(mb.adder_id == 0x8BC688F7 && mb.base_id == 0x59185EF5 && mb.keeps_share, "real ids 0x%08X 0x%08X", mb.adder_id, mb.base_id);
    std::printf("  real resource: Health_Max_Base 0x%08X (slot %d), Health_Max_Adder 0x%08X (slot %d), keeps share %d\n", mb.base_id,
                mb.base_slot, mb.adder_id, mb.adder_slot, mb.keeps_share);
    // every group's formulas are kept, one per slot
    for (const auto& g : groups) CHECK(g.formulas.size() == g.attrs.size() || g.formulas.empty(), "formulas per slot");
}

// ---------------------------------------------------------------- the book and the plan ------------------------------
using kc::maxhp::Book;
using kc::maxhp::Entry;
using kc::maxhp::Plan;
using kc::maxhp::Reading;
constexpr uint64_t A = 0xA, B = 0xB;                                 // two owners
constexpr uint64_t kSpawnStamp = 3ull << 60 | 14500000292ull;        // a SpawnTime stamp (place 3, bit 59 clear)
constexpr uint64_t kOtherSpawn = 3ull << 60 | 14600000000ull;
constexpr uint64_t kTrackerStamp = 3ull << 60 | 1ull << 59 | 42;     // a tracker serial (bit 59 set)

Reading rd(int32_t cur, int32_t base, int32_t adder, uint64_t stamp = kSpawnStamp, bool scaled = true) {
    Reading r;
    r.current = cur, r.base = base, r.adder = adder, r.max = base + adder, r.stamp = stamp, r.rescaled_by_game = scaled;
    return r;
}
// what the service does after a plan: the slot write (the game's formula: max = base + adder, the current value keeps its
// share), then the book's commit
Reading write(const Reading& r, const Plan& p) {
    Reading n = r;
    n.adder += p.adder_delta;
    n.max = n.base + n.adder;
    if (r.max > 0) {
        n.current = static_cast<int32_t>(static_cast<int64_t>(r.current) * n.max / r.max);
        // server 27054986's ScaleToNewMax (0x3ec83..0x3ec95): a nonzero current whose share truncates to 0 stays at 1.
        if (n.current == 0 && r.current != 0) n.current = 1;
    }
    if (p.set_current) n.current = p.current;
    return n;
}

void plan() {
    Book book;
    bool full = false;
    // raise a Vukah (119) to at least 400: Kiln adds 281, full health stays full
    Entry* e = book.raise(10, A, 400, kSpawnStamp, &full);
    CHECK(e && !full && e->target() == 400 && e->applied == 0, "a new raise");
    Reading r = rd(119, 119, 0);
    Plan p = kc::maxhp::plan(*e, r);
    CHECK(!p.gone && p.natural == 119 && p.bonus == 281 && p.adder_delta == 281 && !p.set_current, "119 -> 400: %d %d", p.bonus, p.adder_delta);
    r = write(r, p);
    book.commit(10, p, r);
    CHECK(r.max == 400 && r.current == 400 && e->applied == 281 && e->base_known && e->last_base == 119, "max %d current %d", r.max, r.current);
    // the next Pre with nothing changed: nothing to do
    p = kc::maxhp::plan(*e, r);
    CHECK(p.adder_delta == 0 && !p.set_current && p.bonus == 281, "steady");
    // a stronger creature (511 at level 12) is never lowered: bonus 0, no write
    Entry* s = book.raise(11, A, 400, kOtherSpawn, &full);
    Reading rs = rd(511, 511, 0, kOtherSpawn);
    p = kc::maxhp::plan(*s, rs);
    CHECK(p.bonus == 0 && p.adder_delta == 0 && p.natural == 511, "a stronger creature stays 511");
    book.commit(11, p, rs);
    CHECK(book.find(11) != nullptr, "the raise is held (its natural max may fall later)");
    // ... and when its natural max falls below the target (a player left: base 511 -> 345), Kiln raises it to 400
    rs = rd(345, 345, 0, kOtherSpawn);
    p = kc::maxhp::plan(*s, rs);
    CHECK(p.bonus == 55 && p.adder_delta == 55, "natural fell to 345: +55 (%d)", p.bonus);
    // a second owner: the highest "at least" wins; the first one's release keeps the second's
    book.raise(10, B, 600, kSpawnStamp, &full);
    p = kc::maxhp::plan(*e, r);
    CHECK(e->target() == 600 && p.bonus == 481 && p.adder_delta == 200, "two owners: 600 wins (%d, %d)", p.bonus, p.adder_delta);
    r = write(r, p);
    book.commit(10, p, r);
    CHECK(book.release(10, B) && !book.release(10, B), "a release ends the owner's raise once");
    p = kc::maxhp::plan(*e, r);
    CHECK(p.bonus == 281 && p.adder_delta == -200, "back to the other owner's 400");
    r = write(r, p);
    book.commit(10, p, r);
    // the game's own modifier on the same slot (a buff +60) adds on top of the natural max: Kiln's share shrinks
    r.adder += 60, r.max += 60;
    p = kc::maxhp::plan(*e, r);
    CHECK(p.natural == 179 && p.bonus == 221 && p.adder_delta == -60, "a buff's +60 counts as natural (%d, %d)", p.natural, p.bonus);
    r = write(r, p);
    book.commit(10, p, r);
    CHECK(r.max == 400, "still 400 with the buff");
    r.adder -= 60, r.max -= 60;  // the buff ends (its revert takes its own 60)
    p = kc::maxhp::plan(*e, r);
    CHECK(p.bonus == 281 && p.adder_delta == 60, "the buff's end: Kiln's share back to 281");
    r = write(r, p);
    book.commit(10, p, r);

    // the game's enemy scaling re-bases health (a second player: base 119 -> 176; current = trunc(176 * 400/400) = 176,
    // clamped to the new max 457): Kiln follows the natural max and puts the current value back at its share
    Reading g = r;
    g.base = 176, g.max = 176 + g.adder, g.current = 176;
    p = kc::maxhp::plan(*e, g);
    CHECK(p.natural == 176 && p.bonus == 224 && p.adder_delta == -57 && p.set_current && p.current == 400,
          "re-based: natural %d bonus %d current %d", p.natural, p.bonus, p.current);
    r = write(g, p);
    book.commit(10, p, r);
    CHECK(r.max == 400 && r.current == 400 && e->last_base == 176, "full again: %d/%d", r.current, r.max);
    // half health before the re-base: the game left 88 of base 176, Kiln puts it at half of 400
    g = r;
    g.base = 119, g.max = 119 + g.adder, g.current = 60;  // the player left: base 176 -> 119, current trunc(119*200/400) = 59.5 -> 59
    g.current = 59;
    p = kc::maxhp::plan(*e, g);
    CHECK(p.set_current && p.current == 198 && p.bonus == 281, "half health re-based: %d (share 59/119 of 400)", p.current);
    // a re-base without Kiln's share (applied 0), or on a creature the game does not scale, or a dead one: left alone
    Entry plain;
    plain.targets[A] = 100;
    plain.stamp = kSpawnStamp;
    plain.base_known = true, plain.last_base = 119;
    p = kc::maxhp::plan(plain, rd(176, 176, 0));
    CHECK(!p.set_current && p.bonus == 0, "no share: the game's own re-base stands");
    Entry unscaled = *e;
    p = kc::maxhp::plan(unscaled, rd(100, 150, e->applied, kSpawnStamp, false));
    CHECK(!p.set_current, "no DynamicEnemyScaling: no correction");
    p = kc::maxhp::plan(*e, rd(0, 176, e->applied));
    CHECK(!p.set_current, "dead: never revived");

    // identity: another entity under the id is gone (never written); the game re-made the same one's health: raise again
    p = kc::maxhp::plan(*e, rd(119, 119, 0, kOtherSpawn));
    CHECK(p.gone, "another spawn under the id");
    p = kc::maxhp::plan(*e, rd(119, 119, 0, kSpawnStamp));
    CHECK(!p.gone && p.natural == 119 && p.bonus == 281 && p.adder_delta == 281, "a re-made health (adder 0): raised again (%d)", p.adder_delta);

    // release_owner ends every raise of an owner; the next plan gives the share back; an empty, zero entry is dropped
    CHECK(book.release_owner(A) == 2, "owner A held 2 raises");
    p = kc::maxhp::plan(*e, r);
    CHECK(p.bonus == 0 && p.adder_delta == -224, "released: Kiln's 224 go back (%d)", p.adder_delta);
    r = write(r, p);
    book.commit(10, p, r);
    CHECK(book.find(10) == nullptr && r.max == 176 && r.current == 176, "dropped after its share went back: %d/%d", r.current, r.max);

    // bounds: a target near the top of the s32 range never overflows the slot
    Entry big;
    big.targets[A] = kc::maxhp::kMaxTarget;
    big.stamp = kSpawnStamp;
    p = kc::maxhp::plan(big, rd(100, 100, 2147483000 - 100));
    CHECK(p.bonus >= 0 && static_cast<int64_t>(2147483000 - 100) - big.applied + p.bonus <= INT32_MAX, "no overflow (%d)", p.bonus);
    // the book is bounded
    Book many;
    bool f = false;
    for (uint32_t i = 0; i < kc::maxhp::kMaxEntities; ++i) many.raise(2000 + i, A, 10, 0, &f);
    CHECK(!f && many.size() == kc::maxhp::kMaxEntities, "4096 entities");
    CHECK(many.raise(99999, A, 10, 0, &f) == nullptr && f, "the 4097th is refused (full)");
    CHECK(many.raise(2000, B, 20, 0, &f) != nullptr && !f, "a known entity takes another owner when full");
    many.clear();
    CHECK(many.size() == 0, "clear");
}

void health_floor() {
    Book book;
    bool full = false;
    Entry* e = book.raise(5000, A, 400, kSpawnStamp, &full);
    Reading r = rd(119, 119, 0);
    Plan p = kc::maxhp::plan(*e, r);
    r = write(r, p);
    book.commit(5000, p, r);
    book.release(5000, A);
    // The game's ScaleToNewMax keeps a living creature at 1 when its share would truncate to 0; a dead one stays dead.
    r.current = 1;
    p = kc::maxhp::plan(*e, r);
    CHECK(write(r, p).current == 1, "release at 1/400 must keep the game's living-health floor");
    r.current = 0;
    CHECK(write(r, p).current == 0, "release must not revive a dead creature");
}

void identity() {
    using kc::maxhp::same_entity;
    CHECK(same_entity(kSpawnStamp, kSpawnStamp) && !same_entity(kSpawnStamp, kOtherSpawn), "SpawnTime stamps");
    CHECK(!same_entity(0, kSpawnStamp) && !same_entity(kSpawnStamp, 0), "a spawned entity is never a loaded one");
    CHECK(same_entity(0, 0) && same_entity(0, kTrackerStamp) && same_entity(kTrackerStamp, 0), "a loaded entity kiln.spawn tracks later");
    CHECK(!same_entity(kTrackerStamp, kTrackerStamp + 1), "two tracker records");
    constexpr uint64_t kPlayer = 1ull << 60 | 1ull << 59 | 77;
    CHECK(!same_entity(kPlayer, kPlayer + 1) && same_entity(kPlayer, kPlayer), "player stamps match exactly");
}
}  // namespace

int main() {
    slots();
    plan();
    identity();
    health_floor();
    if (const char* path = std::getenv("KILN_ATTR_RESOURCE"); path && *path) {
        std::ifstream f(path, std::ios::binary);
        std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        if (bytes.empty()) {
            std::printf("FAIL: %s is empty or unreadable\n", path);
            ++g_fail;
        } else {
            real(bytes);
        }
    } else {
        std::printf("KILN_ATTR_RESOURCE not set: the real-resource checks are skipped\n");
    }
    std::printf("max_health_test: %d PASS, %d FAIL\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
