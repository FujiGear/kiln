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
}  // namespace

int main() {
    shapes();
    smallest_wins();
    std::printf("zone_rank: %d checks, %d failures\n", checks, failed);
    return failed ? 1 : 0;
}
