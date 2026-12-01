// SPDX-License-Identifier: MIT
// item_info.h: where keen::ItemInfo keeps itemLevelRange (two u32: min, max) on the running build, from its reflection.
// The items catalog (engine.cpp) and gear writes (gear.cpp) read it there. 0x674 on server 26430253 / client 26430625;
// server 27054986 grew the struct's middle by 4 (sequences +1348 -> +1352 ... itemLevelRange +1652 -> +1656), so the
// 0x674 compiled in before read itemTargetingSetup there. Fake kiln.types: tests/fake_types.h.
#include <cstdio>
#include <cstring>

#include "../item_info.h"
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
    // createPide's spawn site as kiln.items qualifies it before hooking (items/PideSpawn): lea rdx,[rdi+ItemInfo.pidEntity]
    // is +0x54c on 26430253 / client 26430625 and +0x550 on 27054986 (the struct's middle grew by 4 before it); a site
    // pinned at 0x54c kept gear options at creation (items.pide_options, gems.sockets) off on 27054986
    const uint8_t s26[] = {0x48, 0x8b, 0x4d, 0x98, 0x48, 0x8d, 0x97, 0x4c, 0x05, 0x00, 0x00, 0x48, 0x89, 0x8d, 0x80, 0x00, 0x00, 0x00,
                           0x45, 0x8b, 0xcc, 0x48, 0x8b, 0x4d, 0xa0, 0x44, 0x8b, 0xc3, 0x48, 0x89, 0x8d, 0x88, 0x00, 0x00, 0x00};
    uint8_t s27[sizeof s26];
    std::memcpy(s27, s26, sizeof s26);
    s27[7] = 0x50;  // server 27054986 0x1b5091
    const auto a = kitems::item_info::pide_spawn_code(-104, -96, 0x54c);  // pide.list / pide.count are d8 captures, sign-extended
    const auto b = kitems::item_info::pide_spawn_code(-104, -96, 0x550);
    check(a.size() == sizeof s26 && std::memcmp(a.data(), s26, sizeof s26) == 0, "26430253 / client 26430625: createPide's spawn site with pidEntity +0x54c");
    check(b.size() == sizeof s27 && std::memcmp(b.data(), s27, sizeof s27) == 0, "27054986: createPide's spawn site with pidEntity +0x550");
    std::printf("item info: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
