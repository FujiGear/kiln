// SPDX-License-Identifier: MIT
// Protection zones' overlaps (KILN_GAMEPLAY_ZONE_SMALLEST_WINS, since 0.2.0-dev.32.16) through zones.cpp's own table and
// check, with a fake player list. No game, no Wine.
#include "../zones.cpp"

#include <cmath>
#include <cstdarg>
#include <cstdio>

namespace kg {
void logf(int, const char*, ...) {}
bool hooks_denies(uint32_t, KilnOwner) { return true; }
bool build_request(KilnOwner) { return true; }
bool build_installed() { return true; }
std::string build_reason() { return ""; }
}  // namespace kg

namespace {
int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAIL %d %s\n", __LINE__, #x); } } while (0)

constexpr uint64_t kOwnerSteam = 76561198000000001ull, kVisitorSteam = 76561198000000002ull;
constexpr KilnEntity kOwner = 1, kVisitor = 2;

KilnResult KILN_CALL list(uint32_t, KilnPlayer* out, uint32_t cap, uint32_t* n) {
    *n = 2;
    if (cap < 2) return KILN_ERR_BUFFER_TOO_SMALL;
    out[0] = KilnPlayer{};
    out[0].entity = kOwner, out[0].steam_id = kOwnerSteam;
    out[1] = KilnPlayer{};
    out[1].entity = kVisitor, out[1].steam_id = kVisitorSteam;
    return KILN_OK;
}

KilnGameplayZone box(double x0, double y0, double z0, double x1, double y1, double z1, uint32_t deny, bool ranked,
                     const uint64_t* allowed = nullptr, uint32_t n = 0) {
    KilnGameplayZone z{};
    z.size = sizeof z;
    z.deny = deny;
    z.shape = KILN_GAMEPLAY_ZONE_BOX;
    z.flags = ranked ? KILN_GAMEPLAY_ZONE_SMALLEST_WINS : 0;
    z.min = {x0, y0, z0};
    z.max = {x1, y1, z1};
    z.allowed_steam_ids = allowed;
    z.allowed_count = n;
    return z;
}

uint32_t add(const KilnGameplayZone& z) {
    uint32_t id = 0;
    CHECK(kg::zone_add(7, &z, &id) == KILN_OK);
    return id;
}

uint32_t at(KilnEntity who, double x, double y, double z, uint32_t action) {
    return kg::zone_check(who, x, y, z, action);
}

void shapes() {
    using namespace kg::zone_rank;
    const KilnVec3 c{10, 0, 10}, lo{0, -5, 0}, hi{20, 5, 20};
    CHECK(contains(KILN_GAMEPLAY_ZONE_SPHERE, c, 5, lo, hi, 13, 0, 14));   // 3-4-5: on the edge
    CHECK(!contains(KILN_GAMEPLAY_ZONE_SPHERE, c, 5, lo, hi, 13.1, 0, 14));
    CHECK(contains(KILN_GAMEPLAY_ZONE_CYLINDER, c, 5, lo, hi, 13, 5, 14));  // the top edge
    CHECK(!contains(KILN_GAMEPLAY_ZONE_CYLINDER, c, 5, lo, hi, 13, 5.1, 14));
    CHECK(contains(KILN_GAMEPLAY_ZONE_BOX, c, 5, lo, hi, 20, -5, 0));
    CHECK(!contains(KILN_GAMEPLAY_ZONE_BOX, c, 5, lo, hi, 20.01, 0, 0));
    CHECK(volume(KILN_GAMEPLAY_ZONE_BOX, 0, lo, hi) == 20.0 * 10 * 20);
    CHECK(volume(KILN_GAMEPLAY_ZONE_CYLINDER, 1, lo, hi) == kPi * 10);
    CHECK(std::fabs(volume(KILN_GAMEPLAY_ZONE_SPHERE, 3, lo, hi) - 4.0 / 3.0 * kPi * 27) < 1e-9);
    // the whole sphere inside (edges included): what may lift a deny across a sphere (zone_check_sphere)
    CHECK(holds_sphere(KILN_GAMEPLAY_ZONE_SPHERE, c, 5, lo, hi, {12, 0, 10}, 3));
    CHECK(!holds_sphere(KILN_GAMEPLAY_ZONE_SPHERE, c, 5, lo, hi, {12, 0, 10}, 3.01));
    CHECK(holds_sphere(KILN_GAMEPLAY_ZONE_CYLINDER, c, 5, lo, hi, {10, 2, 13}, 2));   // touching its side from inside
    CHECK(!holds_sphere(KILN_GAMEPLAY_ZONE_CYLINDER, c, 5, lo, hi, {10, 3.1, 13}, 2));
    CHECK(!holds_sphere(KILN_GAMEPLAY_ZONE_CYLINDER, c, 5, lo, hi, {10, 2, 13.1}, 2));
    CHECK(holds_sphere(KILN_GAMEPLAY_ZONE_BOX, c, 5, lo, hi, {5, 0, 15}, 5));
    CHECK(!holds_sphere(KILN_GAMEPLAY_ZONE_BOX, c, 5, lo, hi, {5, 0, 15.1}, 5));
    CHECK(!holds_sphere(KILN_GAMEPLAY_ZONE_BOX, c, 5, lo, hi, {5, 0, 15}, 5.1));     // too tall for the box's 10 m
    CHECK(!holds_sphere(KILN_GAMEPLAY_ZONE_BOX, c, 5, lo, hi, {5, std::nan(""), 15}, 1));
    CHECK(!holds_sphere(7, c, 5, lo, hi, {10, 0, 10}, 1));
    CHECK(before(1, 1, 2, 9));    // smaller first
    CHECK(before(2, 9, 2, 1));    // the same size: the newer
    CHECK(!before(2, 1, 2, 9));
    CHECK(!before(3, 9, 2, 1));
}

void smallest_wins() {
    kg::zones_set_players_service(nullptr);
    static KilnPlayersApi players{};
    players.list = &list;
    kg::zones_set_players_service(&players);

    // a ranked zone may deny nothing; a plain zone may not (as before)
    KilnGameplayZone empty = box(0, 0, 0, 1, 1, 1, 0, false);
    uint32_t none = 0;
    CHECK(kg::zone_add(7, &empty, &none) == KILN_ERR_INVALID_ARGUMENT);

    // a big ranked zone that denies interact and loot; the owner is allowed
    const uint64_t owner[] = {kOwnerSteam};
    const uint32_t big = add(box(0, 0, 0, 100, 100, 100, KILN_GAMEPLAY_DENY_INTERACT | KILN_GAMEPLAY_DENY_LOOT, true, owner, 1));
    // a small ranked zone inside it that denies nothing: it lifts the big one's denies inside it
    const uint32_t open = add(box(40, 40, 40, 60, 60, 60, 0, true));
    kg::zones_refresh();
    CHECK(big != 0 && open != 0);
    CHECK(at(kVisitor, 10, 10, 10, KILN_GAMEPLAY_DENY_INTERACT) == big);
    CHECK(at(kOwner, 10, 10, 10, KILN_GAMEPLAY_DENY_INTERACT) == 0);   // the big zone's own allowed player
    CHECK(at(kVisitor, 50, 50, 50, KILN_GAMEPLAY_DENY_INTERACT) == 0); // the small open zone decides inside it
    CHECK(at(kVisitor, 50, 50, 50, KILN_GAMEPLAY_DENY_LOOT) == 0);
    CHECK(at(kVisitor, 10, 10, 10, KILN_GAMEPLAY_DENY_CRAFT) == 0);    // nobody denies craft
    CHECK(at(kVisitor, 200, 10, 10, KILN_GAMEPLAY_DENY_INTERACT) == 0); // outside both

    // a smaller ranked zone inside the open one that denies loot only (no one allowed)
    const uint32_t vault = add(box(45, 45, 45, 55, 55, 55, KILN_GAMEPLAY_DENY_LOOT, true));
    kg::zones_refresh();
    CHECK(at(kVisitor, 50, 50, 50, KILN_GAMEPLAY_DENY_LOOT) == vault);
    CHECK(at(kOwner, 50, 50, 50, KILN_GAMEPLAY_DENY_LOOT) == vault);   // the big zone's owner is not the vault's
    CHECK(at(kVisitor, 50, 50, 50, KILN_GAMEPLAY_DENY_INTERACT) == 0); // the vault does not deny interact
    CHECK(at(kVisitor, 42, 42, 42, KILN_GAMEPLAY_DENY_LOOT) == 0);     // in the open zone, outside the vault

    // the same size as the vault, at the same place, added later: the newest decides
    const uint32_t twin = add(box(45, 45, 45, 55, 55, 55, KILN_GAMEPLAY_DENY_INTERACT, true));
    kg::zones_refresh();
    CHECK(at(kVisitor, 50, 50, 50, KILN_GAMEPLAY_DENY_INTERACT) == twin);
    CHECK(at(kVisitor, 50, 50, 50, KILN_GAMEPLAY_DENY_LOOT) == 0);     // the twin wins and does not deny loot
    // an update keeps a zone's age: the updated vault still loses the tie to the newer twin
    KilnGameplayZone v2 = box(45, 45, 45, 55, 55, 55, KILN_GAMEPLAY_DENY_LOOT | KILN_GAMEPLAY_DENY_CRAFT, true);
    CHECK(kg::zone_update(vault, &v2) == KILN_OK);
    kg::zones_refresh();
    CHECK(at(kVisitor, 50, 50, 50, KILN_GAMEPLAY_DENY_CRAFT) == 0);
    CHECK(kg::zone_remove(twin) == KILN_OK);
    kg::zones_refresh();
    CHECK(at(kVisitor, 50, 50, 50, KILN_GAMEPLAY_DENY_CRAFT) == vault);

    // a plain zone still denies wherever it holds, inside the ranked ones too
    const uint32_t claim = add(box(48, 48, 48, 52, 52, 52, KILN_GAMEPLAY_DENY_INTERACT, false));
    kg::zones_refresh();
    CHECK(at(kVisitor, 50, 50, 50, KILN_GAMEPLAY_DENY_INTERACT) == claim);
    CHECK(at(kVisitor, 46, 46, 46, KILN_GAMEPLAY_DENY_INTERACT) == 0);

    // spheres and boxes compare by volume: a sphere of r 4 (268 m^3) inside the vault box (1000 m^3) wins
    KilnGameplayZone ball{};
    ball.size = sizeof ball;
    ball.shape = KILN_GAMEPLAY_ZONE_SPHERE;
    ball.flags = KILN_GAMEPLAY_ZONE_SMALLEST_WINS;
    ball.center = {50, 50, 46};
    ball.radius = 4;
    const uint32_t sphere = add(ball);
    kg::zones_refresh();
    CHECK(at(kVisitor, 50, 50, 46, KILN_GAMEPLAY_DENY_CRAFT) == 0);    // the sphere denies nothing and wins there
    CHECK(at(kVisitor, 54, 54, 54, KILN_GAMEPLAY_DENY_CRAFT) == vault);
    CHECK(kg::zone_remove(sphere) == KILN_OK);
    CHECK(kg::zone_remove(claim) == KILN_OK);
    CHECK(kg::zone_remove(vault) == KILN_OK);
    CHECK(kg::zone_remove(open) == KILN_OK);
    CHECK(kg::zone_remove(big) == KILN_OK);
    kg::zones_refresh();
    CHECK(kg::zone_count() == 0);
    kg::zones_retire();
}

// ---- the sphere check (zone_denies_sphere: kiln.rules' tool radius) under "smallest wins" ----

constexpr uint32_t T = KILN_GAMEPLAY_DENY_TERRAFORM;

uint32_t ball(KilnEntity who, double x, double y, double z, double r, uint32_t action) {
    return kg::zone_check_sphere(who, KilnVec3{x, y, z}, r, action);
}

KilnGameplayZone round_zone(uint32_t shape, KilnVec3 c, double r, double y0, double y1, uint32_t deny, bool ranked) {
    KilnGameplayZone z{};
    z.size = sizeof z;
    z.deny = deny;
    z.shape = shape;
    z.flags = ranked ? KILN_GAMEPLAY_ZONE_SMALLEST_WINS : 0;
    z.center = c;
    z.radius = r;
    z.min = {0, y0, 0};
    z.max = {0, y1, 0};
    return z;
}

void remove_all() {
    std::vector<uint32_t> ids;
    for (auto& z : kg::g_zones) ids.push_back(z.id);
    for (uint32_t id : ids) CHECK(kg::zone_remove(id) == KILN_OK);
    kg::zones_refresh();
    kg::zones_retire();
}

// work-49 (12-03): a deny of a SMALLEST_WINS zone that reaches into the sphere is lifted only when the WHOLE sphere lies
// inside a flagged zone that ranks before it (smaller; a tie: newer) and does not refuse the action to the player, as
// the point check decides; any part outside such a zone keeps the deny. Plain zones deny wherever they reach, as before.
void sphere_ranked() {
    const uint64_t owner[] = {kOwnerSteam}, visitor[] = {kVisitorSteam};
    const uint32_t big = add(box(0, 0, 0, 100, 100, 100, T, true, owner, 1));
    const uint32_t open = add(box(40, 40, 40, 60, 60, 60, 0, true));
    kg::zones_refresh();
    CHECK(at(kVisitor, 50, 50, 50, T) == 0);           // the point check: the small open zone decides inside it
    CHECK(ball(kVisitor, 50, 50, 50, 5, T) == 0);      // the whole sphere inside the open zone: the big deny is lifted
    CHECK(ball(kVisitor, 50, 50, 50, 10, T) == 0);     // touching the open zone's faces from inside (edges included)
    CHECK(ball(kVisitor, 50, 50, 50, 10.01, T) == big);
    CHECK(at(kVisitor, 58, 50, 50, T) == 0);           // the hit's point is inside the open zone...
    CHECK(ball(kVisitor, 58, 50, 50, 5, T) == big);    // ...but the sphere crosses its edge into the big deny
    CHECK(ball(kVisitor, 10, 10, 10, 3, T) == big);
    CHECK(ball(kOwner, 58, 50, 50, 5, T) == 0);        // the big zone's own allowed player
    CHECK(ball(kVisitor, 50, 50, 50, 5, KILN_GAMEPLAY_DENY_BUILD) == 0);  // nobody denies building
    CHECK(ball(0, 58, 50, 50, 5, T) == 0);             // zones restrict players only
    CHECK(ball(kVisitor, 50, 50, 50, std::nan(""), T) == kg::kZoneUndecided);  // cannot decide: fail closed
    CHECK(ball(kVisitor, 50, 50, 50, -1, T) == kg::kZoneUndecided);
    CHECK(ball(kVisitor, 50, 50, 50, 0, T) == kg::kZoneUndecided);

    // a smaller flagged zone that denies terraforming, inside the open one: it holds or reaches the sphere -> denied
    const uint32_t vault = add(box(45, 45, 45, 55, 55, 55, T, true));
    kg::zones_refresh();
    CHECK(ball(kVisitor, 50, 50, 50, 3, T) != 0);      // inside the vault: the vault decides (deny)
    CHECK(ball(kVisitor, 43, 50, 50, 2.5, T) == vault);  // in the open zone, reaching the vault's face
    CHECK(ball(kVisitor, 42, 50, 50, 2, T) == 0);      // in the open zone, clear of the vault
    CHECK(ball(kOwner, 50, 50, 50, 3, T) == vault);    // the big zone's owner is not the vault's
    CHECK(kg::zone_remove(vault) == KILN_OK);

    // the smallest zone holding the sphere denies terraforming but allows the visitor: it lifts the big deny for them only
    const uint32_t guest = add(box(45, 45, 45, 55, 55, 55, T, true, visitor, 1));
    kg::zones_refresh();
    CHECK(at(kVisitor, 50, 50, 50, T) == 0);
    CHECK(ball(kVisitor, 50, 50, 50, 3, T) == 0);
    CHECK(at(kOwner, 50, 50, 50, T) == guest);
    CHECK(ball(kOwner, 50, 50, 50, 3, T) == guest);
    CHECK(kg::zone_remove(guest) == KILN_OK);

    // a tie: as big as the open zone, at the same place, newer and denying -> it ranks first, nothing is lifted
    const uint32_t twin = add(box(40, 40, 40, 60, 60, 60, T, true));
    kg::zones_refresh();
    CHECK(at(kVisitor, 50, 50, 50, T) == twin);
    CHECK(ball(kVisitor, 50, 50, 50, 5, T) != 0);
    CHECK(kg::zone_remove(twin) == KILN_OK);
    CHECK(kg::zone_remove(open) == KILN_OK);
    // the other way round: a denying zone, then one as big at the same place that denies nothing (newer: it decides)
    const uint32_t shut = add(box(40, 40, 40, 60, 60, 60, T, true));
    const uint32_t reopened = add(box(40, 40, 40, 60, 60, 60, 0, true));
    kg::zones_refresh();
    CHECK(shut != 0 && reopened != 0);
    CHECK(at(kVisitor, 50, 50, 50, T) == 0);
    CHECK(ball(kVisitor, 50, 50, 50, 5, T) == 0);
    CHECK(ball(kVisitor, 50, 50, 50, 10.5, T) == big);

    // a plain zone is never lifted, inside a flagged open zone too
    const uint32_t claim = add(box(48, 48, 48, 52, 52, 52, T, false));
    kg::zones_refresh();
    CHECK(ball(kVisitor, 50, 50, 50, 1, T) == claim);
    CHECK(ball(kVisitor, 44, 50, 50, 2, T) == 0);
    CHECK(kg::zone_remove(claim) == KILN_OK);

    // sphere and cylinder zones as the holder: the sphere must lie wholly inside (edges included)
    add(round_zone(KILN_GAMEPLAY_ZONE_SPHERE, {20, 20, 20}, 8, 0, 0, 0, true));
    add(round_zone(KILN_GAMEPLAY_ZONE_CYLINDER, {80, 0, 80}, 6, 10, 30, 0, true));
    kg::zones_refresh();
    CHECK(ball(kVisitor, 25, 20, 20, 3, T) == 0);      // 5 + 3 = the zone's 8 m
    CHECK(ball(kVisitor, 25.1, 20, 20, 3, T) == big);
    CHECK(ball(kVisitor, 20, 20, 20, 8.01, T) == big);
    CHECK(ball(kVisitor, 83, 20, 80, 3, T) == 0);      // beside the axis: 3 + 3 = the cylinder's 6 m
    CHECK(ball(kVisitor, 83.1, 20, 80, 3, T) == big);
    CHECK(ball(kVisitor, 80, 27, 80, 3, T) == 0);      // up to the top
    CHECK(ball(kVisitor, 80, 27.1, 80, 3, T) == big);
    CHECK(ball(kVisitor, 80, 13, 80, 3, T) == 0);      // down to the bottom
    CHECK(ball(kVisitor, 80, 12.9, 80, 3, T) == big);
    remove_all();
}

// k10's zone_check_sphere as it was before the ranking (56e65f9c): without a SMALLEST_WINS zone that denies the action,
// the check must answer exactly this (the same zone id).
uint32_t k10_sphere(KilnEntity player, KilnVec3 c, double radius, uint32_t action) {
    const kg::ZoneSet* s = kg::g_current.load(std::memory_order_acquire);
    if (!s || !(s->deny_union & action)) return 0;
    const bool is_player = player >= 1 && player <= 1023;
    if (action != KILN_GAMEPLAY_DENY_SPAWN && !is_player) return 0;
    if (!(radius > 0) || !std::isfinite(radius) || !std::isfinite(c.x) || !std::isfinite(c.y) || !std::isfinite(c.z))
        return kg::kZoneUndecided;
    for (auto& zn : s->zones) {
        if (!(zn.deny & action)) continue;
        if (kg::distance2(zn, c) > radius * radius) continue;
        if (action != KILN_GAMEPLAY_DENY_SPAWN && player <= 64 && (zn.allowed_mask & (1ull << (player - 1)))) continue;
        return zn.id;
    }
    return 0;
}

struct Rng {
    uint64_t s;
    uint64_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return s; }
    double real(double lo, double hi) { return lo + (hi - lo) * double(next() >> 11) / double(1ull << 53); }
    uint32_t pick(uint32_t n) { return uint32_t(next() % n); }
};

KilnGameplayZone random_zone(Rng& g, uint32_t deny, bool ranked, const uint64_t* allowed, uint32_t n) {
    const uint32_t shape = g.pick(3);
    const double x = g.real(0, 40), y = g.real(0, 40), z = g.real(0, 40);
    if (shape == KILN_GAMEPLAY_ZONE_BOX) {
        KilnGameplayZone b = box(x, y, z, x + g.real(0.5, 25), y + g.real(0.5, 25), z + g.real(0.5, 25), deny, ranked, allowed, n);
        if (g.pick(4) == 0) b.flags |= KILN_GAMEPLAY_ZONE_ALLOW_ADMINS;
        return b;
    }
    KilnGameplayZone r = round_zone(shape, {x, y, z}, g.real(0.5, 15), y - g.real(0, 10), y + g.real(0.5, 10), deny, ranked);
    r.allowed_steam_ids = allowed;
    r.allowed_count = n;
    return r;
}

const uint64_t kBoth[] = {kOwnerSteam, kVisitorSteam};

void allowed_for(Rng& g, const uint64_t** list, uint32_t* n) {
    switch (g.pick(4)) {
    case 0: *list = kBoth, *n = 1; break;      // the owner
    case 1: *list = kBoth + 1, *n = 1; break;  // the visitor
    case 2: *list = kBoth, *n = 2; break;
    default: *list = nullptr, *n = 0; break;
    }
}

// Without a SMALLEST_WINS zone that denies the action asked about, every answer is k10's (zone ids included).
void sphere_plain_unchanged() {
    Rng g{0x5eed1234abcdull};
    const KilnEntity who[] = {0, kOwner, kVisitor, 3, 70};
    int compared = 0, denied = 0;
    for (int set = 0; set < 60; ++set) {
        const bool with_ranked = set % 2 == 1;  // flagged zones that deny nothing, or building only
        const uint32_t n = 1 + g.pick(7);
        for (uint32_t i = 0; i < n; ++i) {
            const uint64_t* list; uint32_t count;
            allowed_for(g, &list, &count);
            const uint32_t deny = (g.pick(2) ? T : 0) | (g.pick(2) ? KILN_GAMEPLAY_DENY_BUILD : 0) |
                                  (g.pick(3) == 0 ? KILN_GAMEPLAY_DENY_SPAWN : 0);
            add(random_zone(g, deny ? deny : T, false, list, count));
            if (with_ranked) add(random_zone(g, g.pick(2) ? KILN_GAMEPLAY_DENY_BUILD : 0, true, list, count));
        }
        kg::zones_refresh();
        const uint32_t actions[] = {T, KILN_GAMEPLAY_DENY_SPAWN, KILN_GAMEPLAY_DENY_BUILD};
        for (int q = 0; q < 120; ++q) {
            const KilnVec3 c{g.real(-10, 60), g.real(-10, 60), g.real(-10, 60)};
            const double r = q % 40 == 0 ? (q % 80 == 0 ? std::nan("") : -2.0) : g.real(0.25, 8);
            for (uint32_t a = 0; a < (with_ranked ? 2u : 3u); ++a)
                for (KilnEntity p : who) {
                    const uint32_t want = k10_sphere(p, c, r, actions[a]);
                    CHECK(kg::zone_check_sphere(p, c, r, actions[a]) == want);
                    ++compared;
                    denied += want != 0;
                }
        }
        remove_all();
    }
    CHECK(compared > 10000 && denied > 1000 && denied < compared - 1000);  // both answers well represented
}

// Sound against the point check: where the sphere check allows, every position inside the sphere is allowed; where it
// denies with a zone, that zone reaches the sphere and refuses the action to the player.
void sphere_matches_points() {
    Rng g{0xfeedc0ffee77ull};
    const KilnEntity who[] = {kOwner, kVisitor, 3};
    int allowed = 0, denied = 0;
    for (int set = 0; set < 80; ++set) {
        const uint32_t n = 2 + g.pick(8);
        for (uint32_t i = 0; i < n; ++i) {
            const uint64_t* list; uint32_t count;
            allowed_for(g, &list, &count);
            const bool ranked = g.pick(4) != 0;
            add(random_zone(g, ranked ? (g.pick(3) ? T : 0) : T, ranked, list, count));
        }
        kg::zones_refresh();
        for (int q = 0; q < 150; ++q) {
            const KilnVec3 c{g.real(0, 60), g.real(0, 60), g.real(0, 60)};
            const double r = g.real(0.25, 6);
            for (KilnEntity p : who) {
                const uint32_t z = ball(p, c.x, c.y, c.z, r, T);
                CHECK(z != kg::kZoneUndecided);
                if (z) {
                    ++denied;
                    const kg::Zone* hit = nullptr;  // from the published snapshot: it holds the allowed players
                    for (auto& zn : kg::g_current.load()->zones) if (zn.id == z) hit = &zn;
                    CHECK(hit && kg::distance2(*hit, c) <= r * r && kg::zone_refuses(*hit, p, T, KILN_GAMEPLAY_KIND_ALL));
                    continue;
                }
                ++allowed;
                const double k = 0.999 * r;  // inside the sphere, clear of its surface's rounding
                const double pts[][3] = {{0, 0, 0}, {k, 0, 0}, {-k, 0, 0}, {0, k, 0}, {0, -k, 0}, {0, 0, k}, {0, 0, -k}};
                for (auto& d : pts) CHECK(at(p, c.x + d[0], c.y + d[1], c.z + d[2], T) == 0);
                for (int s = 0; s < 12; ++s) {
                    double dx, dy, dz;
                    do { dx = g.real(-1, 1), dy = g.real(-1, 1), dz = g.real(-1, 1); } while (dx * dx + dy * dy + dz * dz > 1);
                    CHECK(at(p, c.x + k * dx, c.y + k * dy, c.z + k * dz, T) == 0);
                }
            }
        }
        remove_all();
    }
    CHECK(allowed > 1000 && denied > 1000);
}
}  // namespace

int main() {
    shapes();
    smallest_wins();
    sphere_ranked();
    sphere_plain_unchanged();
    sphere_matches_points();
    std::printf("zone_rank: %d checks, %d failures\n", checks, failed);
    return failed ? 1 : 0;
}
