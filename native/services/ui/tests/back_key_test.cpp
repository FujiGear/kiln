// Who takes Back (Escape, a controller's B) while the Kiln menu shows, and the host's lease on it (back_key.h,
// 0.2.0-dev.32.2). Built and run by tests/run.sh (g++, sanitizers).
#include "../back_key.h"

#include <cstdio>
#include <cstdlib>

using kui::back::kLeaseMs;
using kui::back::Lease;
using kui::back::route;
using kui::back::Taker;

static int failures = 0;
static int checks = 0;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        ++checks;                                                                        \
        if (!(c)) {                                                                      \
            std::fprintf(stderr, "%s:%d: CHECK(%s) failed\n", __FILE__, __LINE__, #c); \
            ++failures;                                                                  \
        }                                                                                \
    } while (0)

int main() {
    // without a claim: exactly as before (kiln.ui leaves the page or closes the menu; a text field first; nothing shown:
    // the key goes on)
    CHECK(route(true, false, false, true) == Taker::kiln);
    CHECK(route(true, true, false, true) == Taker::field);
    CHECK(route(true, false, false, false) == Taker::none);
    CHECK(route(false, false, false, true) == Taker::none);  // another key, or a release
    // with a claim and the menu showing: the host's (kiln.ui passes it on)
    CHECK(route(true, false, true, true) == Taker::host);
    // a claim never takes Escape from a text field, nor acts without a menu
    CHECK(route(true, true, true, true) == Taker::field);
    CHECK(route(true, false, true, false) == Taker::none);
    CHECK(route(false, false, true, true) == Taker::none);
    // every combination: kiln.ui acts exactly when it did before, unless the claim holds
    for (int bits = 0; bits < 16; ++bits) {
        const bool esc = bits & 1, text = bits & 2, claimed = bits & 4, shows = bits & 8;
        const bool before = esc && !text && shows;  // dispatch_key's two lines before the claim existed
        CHECK((route(esc, text, claimed, shows) == Taker::kiln) == (before && !claimed));
        CHECK((route(esc, text, claimed, shows) == Taker::host) == (before && claimed));
    }
    static_assert(route(true, false, true, true) == Taker::host, "constexpr");

    // the lease: held from the claim for kLeaseMs, then lapses by itself
    {
        Lease l;
        CHECK(!l.held(0) && !l.held(1000));  // never claimed
        l.claim(1000);
        CHECK(l.held(1000));
        CHECK(l.held(1000 + kLeaseMs));
        CHECK(!l.held(1000 + kLeaseMs + 1));  // the host stopped renewing (unloaded, faulted): Escape is kiln.ui's again
        // dispatch_key reads the clock, then the lease: the render thread's renewal in between is stamped a tick later.
        // That claim holds (it used to read as "not held", and kiln.ui closed the whole menu under the shell's Back)
        CHECK(l.held(1000 - 16));
        CHECK(l.held(1000 - kLeaseMs) && !l.held(1000 - kLeaseMs - 1));  // never further apart than the lease
        l.claim(5000);                        // renewed each frame
        CHECK(l.held(5016) && l.held(5400));
        l.clear();
        CHECK(!l.held(5016));
        l.claim(0);  // a zero clock still claims
        CHECK(l.held(1) && !l.held(2 + kLeaseMs));
    }

    if (failures) {
        std::fprintf(stderr, "back_key_test: %d of %d checks failed\n", failures, checks);
        return EXIT_FAILURE;
    }
    std::printf("back_key_test: ok (%d checks)\n", checks);
    return EXIT_SUCCESS;
}
