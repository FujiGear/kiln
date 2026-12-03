// SPDX-License-Identifier: MIT
// kiln.players' gameplay flag and its capability row (gameplay_flags.h, since 0.2.0-dev.32.17), without the game.
#include "../gameplay_flags.h"

#include <cstdio>

static int checks = 0, failures = 0;
#define CHECK(x)                                                   \
    do {                                                           \
        ++checks;                                                  \
        if (!(x)) {                                                \
            ++failures;                                            \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
        }                                                          \
    } while (0)

using namespace kiln::players;

int main() {
    constexpr uint32_t rec = KILN_PLAYER_FROM_RECORDS | KILN_PLAYER_HAS_PERMISSIONS;
    constexpr uint32_t both = KILN_PLAYER_HAS_GAMEPLAY | KILN_PLAYER_IN_GAMEPLAY;
    // a record in game: the game's answer, and only it
    CHECK(with_gameplay(rec, KILN_PLAYER_IN_GAME, 1) == (rec | both));
    CHECK(with_gameplay(rec, KILN_PLAYER_IN_GAME, 0) == (rec | KILN_PLAYER_HAS_GAMEPLAY));
    // not read (no PlayerInput, a fault): unknown, never "ready"
    CHECK(with_gameplay(rec, KILN_PLAYER_IN_GAME, -1) == rec);
    // last step's bits never survive a scan that did not read them
    CHECK(with_gameplay(rec | both, KILN_PLAYER_IN_GAME, -1) == rec);
    CHECK(with_gameplay(rec | both, KILN_PLAYER_IN_GAME, 0) == (rec | KILN_PLAYER_HAS_GAMEPLAY));
    // joining or leaving connections, and log-only entries (their entity is a guess), get nothing
    CHECK(with_gameplay(rec, KILN_PLAYER_JOINING, 1) == rec);
    CHECK(with_gameplay(rec, KILN_PLAYER_LEAVING, 1) == rec);
    CHECK(with_gameplay(KILN_PLAYER_FROM_LOG, KILN_PLAYER_IN_GAME, 1) == KILN_PLAYER_FROM_LOG);
    // the new bits do not collide with v1's
    CHECK((both & 0x3Fu) == 0);

    // the row: off without the reflection or the records, pending until a world ran, then the build's answer
    GameplayRow r = gameplay_row(false, true, true, 1, "");
    CHECK(r.state == KILN_CAP_UNAVAILABLE && r.reason == KILN_CAP_REASON_SYMBOL_MISSING && !r.text.empty());
    r = gameplay_row(true, false, false, -1, "");
    CHECK(r.state == KILN_CAP_UNAVAILABLE && r.reason == KILN_CAP_REASON_SYMBOL_MISSING);
    r = gameplay_row(true, false, true, -1, "");
    CHECK(r.state == KILN_CAP_UNAVAILABLE && r.reason == KILN_CAP_REASON_FAULTED);
    r = gameplay_row(true, true, false, -1, "");
    CHECK(r.state == KILN_CAP_PENDING && r.reason == KILN_CAP_REASON_SESSION);
    r = gameplay_row(true, true, true, 0, "no field");
    CHECK(r.state == KILN_CAP_UNAVAILABLE && r.reason == KILN_CAP_REASON_SYMBOL_MISSING && r.text == "no field");
    r = gameplay_row(true, true, true, 1, "");
    CHECK(r.state == KILN_CAP_AVAILABLE && r.reason == KILN_CAP_REASON_NONE);
    std::printf("gameplay_flags_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
