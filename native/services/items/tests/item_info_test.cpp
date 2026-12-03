// SPDX-License-Identifier: MIT
// item_info.h: where keen::ItemInfo keeps itemLevelRange (two u32: min, max) on the running build, from its reflection.
// The items catalog (engine.cpp) and gear writes (gear.cpp) read it there. 0x674 on server 26430253 / client 26430625;
// server 27054986 grew the struct's middle by 4 (sequences +1348 -> +1352 ... itemLevelRange +1652 -> +1656), so the
// 0x674 compiled in before read itemTargetingSetup there. Fake kiln.types: tests/fake_types.h.
#include <cstddef>
#include <cstdio>
#include <cstring>

#include "../item_info.h"
#include "../qualified_code.h"
#include "fake_types.h"

namespace {
int failures = 0;
void check(bool ok, const char* why) { std::printf("%s %s\n", ok ? "PASS" : "FAIL", why); failures += !ok; }
fake_types::Catalog build(uint64_t levels) {
    fake_types::Catalog c;
    c.add("keen::uint32", 4, KILN_TYPE_U32);
    c.add_struct("keen::ItemLevelRange", 8, {{"min", "keen::uint32", 0}, {"max", "keen::uint32", 4}});
    c.add_struct("keen::ItemInfo", 2088, {{"itemId", "keen::uint32", 0}, {"itemLevelRange", "keen::ItemLevelRange", levels}});
    return c;
}
}  // namespace

int main() {
    fake_types::Catalog old_build = build(0x674), new_build = build(0x678);
    fake_types::current = &old_build;
    KilnTypesApi t = fake_types::api(&old_build);
    check(kitems::item_info::level_range(&t) == 0x674, "26430253 / client 26430625: ItemInfo.itemLevelRange at 0x674");
    fake_types::current = &new_build;
    t = fake_types::api(&new_build);
    check(kitems::item_info::level_range(&t) == 0x678, "27054986: ItemInfo.itemLevelRange at 0x678");
    check(kitems::item_info::level_range(nullptr) == -1, "without kiln.types: unknown (the catalog reports no level range)");
    fake_types::Catalog wrong;
    wrong.add("keen::uint32", 4, KILN_TYPE_U32);
    wrong.add_struct("keen::ItemInfo", 2088, {{"itemLevelRange", "keen::uint32", 0x674}});
    fake_types::current = &wrong;
    t = fake_types::api(&wrong);
    check(kitems::item_info::level_range(&t) == -1, "a field that is not 8 bytes: unknown, never read as a range");
    // createPide's spawn site (items/PideSpawn): since 0.2.0-dev.32.16 its sigdb pattern holds the whole sequence the mid
    // hook relies on (mov rcx,[rbp+pide.list] .. mov [rbp+0x88],rcx; pidEntity +0x54c on 26430253 / client 26430625,
    // +0x550 on 27054986, captured), and items/PideSpawnEnd closes it: kiln.items only asks kiln.hooks whether another
    // module changed [items/PideSpawn, items/PideSpawnEnd) before it hooks (qualified_range)
    static uintptr_t asked_at = 0;
    static size_t asked_size = 0;
    static uint32_t live = KILN_CODE_ORIGINAL;
    KilnHooksApi hooks{};
    hooks.header = {sizeof hooks, 2};
    hooks.code_state = [](uintptr_t at, size_t size, uint32_t* state, uint64_t* generation) -> KilnResult {
        asked_at = at, asked_size = size, *state = live, *generation = 1;
        return KILN_OK;
    };
    const uintptr_t site = 0x1401b5091;
    check(kitems::qualified_range(&hooks, site, site + 35) && asked_at == site && asked_size == 35,
          "the spawn site's range [items/PideSpawn, items/PideSpawnEnd) is asked, whole");
    live = KILN_CODE_MANAGED;
    check(kitems::qualified_range(&hooks, site, site + 35), "a kiln.hooks detour there is Kiln's own: qualified");
    for (uint32_t bad : {KILN_CODE_FOREIGN, KILN_CODE_UNKNOWN}) {
        live = bad;
        check(!kitems::qualified_range(&hooks, site, site + 35), "another module's code or unreadable bytes there: refused");
    }
    live = KILN_CODE_ORIGINAL;
    asked_size = 0;
    check(!kitems::qualified_range(&hooks, site, site) && !kitems::qualified_range(&hooks, site, site - 1) &&
              !kitems::qualified_range(&hooks, 0, 35) && !kitems::qualified_range(&hooks, site, 0) &&
              !kitems::qualified_range(&hooks, site, site + KILN_HOOKS_CODE_RANGE_MAX + 1) && asked_size == 0,
          "an end that is not after the site (a lost or moved items/PideSpawnEnd) or a range over the limit: refused unasked");
    check(!kitems::qualified_range(nullptr, site, site + 35), "without kiln.hooks: refused");
    KilnHooksApi old_hooks = hooks;
    old_hooks.header.size = offsetof(KilnHooksApi, code_state);
    check(!kitems::qualified_range(&old_hooks, site, site + 35), "a kiln.hooks table without code_state: refused");
    std::printf("item info: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
