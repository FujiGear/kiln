// SPDX-License-Identifier: MIT
// kab::input_none (engine.h): the keen::ecs::PlayerInputType value kiln.abilities passes TriggerSequence for "no input"
// is the build's own Count, from its reflection (kiln.types). Server 27054986 inserted BuildingModeFlyHorizonLock at 40,
// so the 0x38 compiled in before named Sneak there. Fake kiln.types: native/services/rules/tests/stubs.
#include <cstdio>

#include "engine.h"
#include "fake_game_types.h"

namespace {
int failures = 0;
void check(bool ok, const char* why) { std::printf("%s %s\n", ok ? "PASS" : "FAIL", why); failures += !ok; }
}  // namespace

int main() {
    fake_types::use(fake_types::kOld);
    check(kab::input_none(fake_types::types()) == 56, "server 26430253 / client 26430625: PlayerInputType.Count is 56 (0x38)");
    fake_types::use(fake_types::kNew);
    check(kab::input_none(fake_types::types()) == 57, "server 27054986: PlayerInputType.Count is 57, not Sneak's 56");
    check(kab::input_none(nullptr) == -1, "without kiln.types: none (TriggerSequence is not called)");
    std::printf("input none: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
