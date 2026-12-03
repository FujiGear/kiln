// SPDX-License-Identifier: MIT
// game_request.h: where GameTree.GameRequest writes and reads, from the build's reflection (kiln.types), on the layouts of
// server 26430253 / client 26430625 and of server 27054986 / client 27054636 / 27063612 (kiln#175), from the game's own
// type tables (sigdb/types/<side>/<sha>.json). The update grew keen::ecs::PlayerInput 1472 -> 1480 (ClientCursorInput
// 168 -> 176, after unlockSkillAction) and keen::ecs::PlayerState 96 -> 104; unlockSkillAction stayed at +0x180, which
// the game's input handler reads on all five builds (sigdb skills/input.unlock). A PlayerInput size of 1472 compiled in
// refused every request on the new builds. Fake kiln.types: native/services/items/tests/fake_types.h.
#include <cstdio>
#include <cstring>
#include <fstream>
#include <vector>

#include "fake_types.h"
#include "game_request.h"
#include "nlohmann/json.hpp"

namespace {
int failures = 0;
void check(bool ok, const char* why) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", why);
    failures += !ok;
}

struct Shape {
    uint32_t input = 1472, data = 952, cursor = 168, mask = 928, unlock = 376, player_state = 96;
    const char* unlock_name = "unlockSkillAction";
    uint32_t perks_at = 1;
};
const Shape kOld{};                                   // server 26430253, client 26430625
const Shape kNew{1480, 960, 176, 936, 376, 104};      // server 27054986, client 27054636 / 27063612

// The live player records, not a last-Pre list(): a join can happen between the snapshot and this request.
KilnPlayersStatus player_status{};
std::vector<KilnPlayerSlotRaw> player_slots;
int failed_slot = -1;
KilnResult KILN_CALL status(KilnPlayersStatus* out) {
    *out = player_status;
    return KILN_OK;
}
KilnResult KILN_CALL raw_slot(uint32_t slot, KilnPlayerSlotRaw* out) {
    if (static_cast<int>(slot) == failed_slot) return KILN_ERR_INTERNAL;
    if (slot >= player_slots.size()) return KILN_ERR_INVALID_ARGUMENT;
    *out = player_slots[slot];
    return KILN_OK;
}
KilnPlayersApi players_api() {
    player_status = {};
    player_status.size = sizeof player_status;
    player_status.source = KILN_PLAYERS_SOURCE_RECORDS;
    player_status.records = player_status.layout_ok = 1;
    player_status.slots = 2;
    player_slots.assign(player_status.slots, {});
    failed_slot = -1;
    KilnPlayersApi p{};
    p.header = {sizeof p, KILN_PLAYERS_VERSION};
    p.status = &status;
    p.raw_slot = &raw_slot;
    return p;
}

void client_owned(const kiln::skills::request::Input& L) {
    using namespace kiln::skills::request;
    KilnPlayersApi p = players_api();
    std::vector<uint8_t> in(L.size, 0), before;
    const uint32_t client_version = 10, client_node = 0xc01ee111;
    std::memcpy(in.data() + L.version, &client_version, sizeof client_version);
    std::memcpy(in.data() + L.skill_id, &client_node, sizeof client_node);
    before = in;
    // The host and a remote player both have a live player record. Do not key this on process side, the entity's
    // numeric id, peer != 0 (a local peer may be zero), or the snapshot's in_game count (still zero here).
    player_slots[1].entity = 72;
    player_slots[1].state = 3;
    for (uint32_t peer : {0u, 65u}) {
        player_slots[1].peer = peer;
        for (uint32_t op : {0u, 1u, 2u}) {
            in = before;
            std::string why;
            const auto rc = write_unlock(in.data(), L, op, 0x12345678, &p, 72, &why);
            check(rc == KILN_ERR_UNAVAILABLE && why.find("client") != std::string::npos && in == before,
                  "host/remote unlock, unlearn, reset: refuse with a client reason before changing any byte");
        }
    }
    // InputApply copies the client's version back. After a refused server injection the skill handler's equality
    // test still sees it consumed: no replay of the old client action, and no synthetic version collision.
    uint32_t consumed = client_version, restored = 0;
    in = before;
    std::string why;
    const auto rc = write_unlock(in.data(), L, 2, 0, &p, 72, &why);
    std::memcpy(&restored, in.data() + L.version, sizeof restored);
    if (restored != consumed) consumed = restored;  // handler stores the observed version even on an action failure
    in = before;                                  // next InputApply restores the client's packet
    std::memcpy(&restored, in.data() + L.version, sizeof restored);
    check(rc == KILN_ERR_UNAVAILABLE && restored == consumed, "client input restored after a refused request cannot replay the old action");
    in = before;
    check(write_unlock(in.data(), L, 0, 1, &p, 99, &why) == KILN_OK && in != before,
          "a clientless player-template entity still accepts the request (same world, other client connected)");
    for (int missing = 0; missing < 4; ++missing) {
        p = players_api();
        if (missing == 0) p.raw_slot = nullptr;
        if (missing == 1) player_status.records = 0;
        if (missing == 2) player_status.simulated = 1;
        if (missing == 3) failed_slot = 1;
        in = before;
        why.clear();
        check(write_unlock(in.data(), L, 2, 0, &p, 72, &why) == KILN_ERR_UNAVAILABLE && !why.empty() && in == before,
              "missing, log-only, simulated or unreadable ownership: fail closed without writing");
    }
    in = before;
    why.clear();
    check(write_unlock(in.data(), L, 0, 1, nullptr, 72, &why) == KILN_ERR_UNAVAILABLE && !why.empty() && in == before,
          "no kiln.players: only input requests refuse, with an ownership reason");
}

fake_types::Catalog build(const Shape& s) {
    using F = fake_types::Field;
    fake_types::Catalog c;
    c.add("keen::bool", 1, KILN_TYPE_BOOL);
    c.add("keen::uint8", 1, KILN_TYPE_U8);
    c.add("keen::uint32", 4, KILN_TYPE_U32);
    c.add("keen::Time", 8, KILN_TYPE_S64);
    c.add("keen::SkillNodeId", 4, KILN_TYPE_U32);
    c.add("keen::VersionedDataVersion", 4, KILN_TYPE_U32);
    c.add("keen::InventorySlotIndex", 1, KILN_TYPE_U8);
    c.add_struct("keen::ecs::EntityId", 4, {F{"id", "keen::uint32", 0}});
    c.add_struct("keen::VersionedData", 4, {F{"version", "keen::VersionedDataVersion", 0}});
    c.add_struct("keen::SkillUnlockLevel", 1, {F{"value", "keen::uint8", 0}});
    c.add("keen::StaticArray<keen::SkillNodeId,256>", 1024, KILN_TYPE_STATIC_ARRAY);
    c.add("keen::StaticArray<keen::ecs::EntityId,256>", 1024, KILN_TYPE_STATIC_ARRAY);
    c.add("keen::StaticArray<keen::SkillUnlockLevel,256>", 256, KILN_TYPE_STATIC_ARRAY);
    c.add_struct("keen::ecs::UnlockSkillAction", 12,
                 {F{"skillId", "keen::SkillNodeId", 0}, F{"unlearnSkill", "keen::bool", 4}, F{"resetAllSkills", "keen::bool", 5},
                  F{"versionData", "keen::VersionedData", 8}});
    c.add_struct("keen::ecs::ClientCursorInput", s.cursor, {F{"isCursorAttachedToProp", "keen::bool", s.cursor - 8}});
    c.add("keen::ecs::ClientPlayerStateMask", 8, KILN_TYPE_BITMASK64);
    c.add_struct("keen::ecs::ClientPlayerInputData", s.data,
                 {F{s.unlock_name, "keen::ecs::UnlockSkillAction", s.unlock}, F{"cursorInput", "keen::ecs::ClientCursorInput", 760},
                  F{"mask", "keen::ecs::ClientPlayerStateMask", s.mask}});
    c.add_struct("keen::ecs::PlayerInput", s.input,
                 {F{"serverTime", "keen::Time", 0}, F{"fromClient", "keen::ecs::ClientPlayerInputData", 8}});
    c.add_struct("keen::ecs::UnlockedSkillNodes", 2316,
                 {F{"initialized", "keen::bool", 0}, F{"knownSkillNodes", "keen::StaticArray<keen::SkillNodeId,256>", 4},
                  F{"activeSkillImpacts", "keen::StaticArray<keen::ecs::EntityId,256>", 1028},
                  F{"unlockLevel", "keen::StaticArray<keen::SkillUnlockLevel,256>", 2052}, F{"version", "keen::uint32", 2308},
                  F{"changeCount", "keen::uint8", 2312}});
    c.add_struct("keen::ecs::PerkContainerNew", 2, {F{"availablePerks", "keen::uint8", 0}, F{"unlockedPerks", "keen::uint8", s.perks_at}});
    c.add_struct("keen::InventorySlotId", 8, {F{"entityId", "keen::ecs::EntityId", 0}, F{"slotIndex", "keen::InventorySlotIndex", 4}});
    c.add_struct("keen::ecs::EquipmentSlotData", 160, {F{"vanityHead", "keen::InventorySlotId", 0}, F{"backpack", "keen::InventorySlotId", 152}});
    c.add_struct("keen::ActionbarSlotSelection", 1, {F{"index", "keen::InventorySlotIndex", 0}});
    c.add_struct("keen::ecs::SlotSelection", 216,
                 {F{"equipment", "keen::ecs::EquipmentSlotData", 0}, F{"actionbarSlotSelection", "keen::ActionbarSlotSelection", 192}});
    c.add("keen::ecs::PlayerState", s.player_state, KILN_TYPE_STRUCT);
    return c;
}

kiln::skills::request::Layout layout_of(fake_types::Catalog& c) {
    KilnTypesApi t = fake_types::api(&c);
    return kiln::skills::request::resolve(&t);
}

bool same_input(const kiln::skills::request::Input& a, uint32_t size, uint32_t id, uint32_t unlearn, uint32_t reset, uint32_t ver) {
    return a.size == size && a.skill_id == id && a.unlearn == unlearn && a.reset_all == reset && a.version == ver;
}

// The game's own type table of a build, as committed in sigdb/types/<side>/<sha>.json (the data kiln.types reads at
// runtime). The fake has no typedef targets, so a typedef becomes a primitive of its size (the resolver only follows
// structs by name and reads sizes).
bool load_dump(const std::string& path, fake_types::Catalog* c) {
    std::ifstream f(path);
    if (!f) return false;
    const auto d = nlohmann::json::parse(f, nullptr, false);
    if (d.is_discarded() || !d.contains("types")) return false;
    for (const auto& t : d["types"]) {
        uint8_t kind = t.value("kind", 0);
        const uint32_t size = t.value("size", 0u);
        if (kind == KILN_TYPE_TYPEDEF) kind = size == 1 ? KILN_TYPE_U8 : size == 2 ? KILN_TYPE_U16 : size == 4 ? KILN_TYPE_U32 : KILN_TYPE_U64;
        std::vector<fake_types::Field> fields;
        if (kind == KILN_TYPE_STRUCT && t.contains("fields"))
            for (const auto& fl : t["fields"]) fields.push_back({fl.value("name", ""), fl.value("type", ""), fl.value("offset", 0ull)});
        const uint32_t count = kind == KILN_TYPE_STRUCT ? static_cast<uint32_t>(fields.size()) : 0;
        c->add(t.value("qualifiedName", ""), size, kind, count, std::move(fields));
    }
    return true;
}

// Every build Kiln has a reflection dump of: what the resolver gives on its real type table.
void real_builds(const std::string& repo) {
    using namespace kiln::skills::request;
    struct Want {
        const char* label;
        const char* dump;
        uint32_t input, player_state;
    };
    const Want builds[] = {
        {"server 26430253", "server/f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2", 1472, 96},
        {"server 27054986", "server/d6037fd60049a7f4a596f8d5015441e27ffa8d607893ed57231d8cb1c08a3605", 1480, 104},
        {"client 26430625", "client/5d9ef2f140b8ed49e30dbee655841b89d08baec20f799a1817e171a18a850c77", 1472, 96},
        {"client 27054636", "client/9dc2f50dbc4e1734e75bdfc1f76cba141e5013529fa2b6b3f1af04398470253c", 1480, 104},
        {"client 27063612", "client/20f1d447dffba3f027295ce8923296305b3ca7cd3db7e582c6030b958c306e9d", 1480, 104},
        {"client 27093864", "client/12360f808cd3116e4169269e7f8ffd012cdb37ed38956c8dbfebf3bc0bb4bc33", 1480, 104},
    };
    for (const Want& w : builds) {
        fake_types::Catalog c;
        const std::string path = repo + "/sigdb/types/" + w.dump + ".json";
        if (!load_dump(path, &c)) {
            check(false, ("reflection dump readable: " + path).c_str());
            continue;
        }
        const Layout L = layout_of(c);
        const std::string tag = std::string(w.label) + " (its own type table): ";
        check(L.input_why.empty() && same_input(L.input, w.input, 0x180, 0x184, 0x185, 0x188),
              (tag + "PlayerInput " + std::to_string(w.input) + " B, unlockSkillAction +0x180 {+0, +4, +5, versionData.version +8}").c_str());
        if (!L.input_why.empty()) std::printf("  reason: %s\n", L.input_why.c_str());
        check(L.unlocked_why.empty() && L.unlocked.size == 2316 && L.unlocked.ids == 4 && L.unlocked.levels == 0x804 &&
                  L.unlocked.slots == 256 && L.perks_why.empty() && L.perks.at == 1 && L.hotbar_why.empty() && L.hotbar.at == 0xc0 &&
                  L.hotbar.size == 216,
              (tag + "UnlockedSkillNodes 2316 B (+4 ids, +0x804 levels, 256), PerkContainerNew +1, SlotSelection +0xc0 of 216").c_str());
        if (!L.unlocked_why.empty()) std::printf("  reason: %s\n", L.unlocked_why.c_str());
        check(L.equip_why.empty() && L.equip.player_state == w.player_state && L.equip.count == 20 && L.equip.stride == 8 &&
                  L.equip.entity == 0 && L.equip.index == 4,
              (tag + "PlayerState " + std::to_string(w.player_state) + " B, 20 equipment slots {entityId +0, slotIndex +4}").c_str());
        if (!L.equip_why.empty()) std::printf("  reason: %s\n", L.equip_why.c_str());
    }
}
}  // namespace

int main(int argc, char** argv) {
    using namespace kiln::skills::request;
    fake_types::Catalog old_build = build(kOld), new_build = build(kNew);
    const Layout o = layout_of(old_build), n = layout_of(new_build);

    // ops 0-2: PlayerInput.fromClient.unlockSkillAction
    check(o.input_why.empty() && same_input(o.input, 1472, 0x180, 0x184, 0x185, 0x188),
          "26430253 / 26430625: PlayerInput 1472 B, unlockSkillAction {skillId +0x180, unlearnSkill +0x184, resetAllSkills +0x185, versionData +0x188}");
    check(n.input_why.empty() && same_input(n.input, 1480, 0x180, 0x184, 0x185, 0x188),
          "27054986 / 27054636 / 27063612: PlayerInput 1480 B (ClientCursorInput grew after the action), the action still at +0x180");
    check(n.input.size == 1480 && o.input.size != n.input.size,
          "kiln#175: the hosted world's 1480-byte PlayerInput is this build's own size, not refused for a 1472 compiled in");
    Shape moved = kNew;
    moved.unlock = 384;  // an update that inserts an action before it: the offsets follow the build
    fake_types::Catalog moved_build = build(moved);
    const Layout m = layout_of(moved_build);
    check(m.input_why.empty() && same_input(m.input, 1480, 0x188, 0x18c, 0x18d, 0x190),
          "a build whose unlockSkillAction moved (+0x178 -> +0x180 in ClientPlayerInputData): every field follows (+0x188..)");
    Shape renamed = kNew;
    renamed.unlock_name = "skillAction";
    fake_types::Catalog renamed_build = build(renamed);
    const Layout r = layout_of(renamed_build);
    check(!r.input_why.empty() && r.input_why.find("unlockSkillAction") != std::string::npos && r.unlocked_why.empty() &&
              r.hotbar_why.empty(),
          "a build without ClientPlayerInputData.unlockSkillAction: requests 0-2 off with a reason naming it, the lab parts still on");
    std::printf("  reason: %s\n", r.input_why.c_str());
    const Layout none = resolve(nullptr);
    check(!none.types && !none.input_why.empty() && !none.unlocked_why.empty() && !none.perks_why.empty() && !none.hotbar_why.empty() &&
              !none.equip_why.empty(),
          "without kiln.types: every request off with a reason (never an assumed layout)");
    // the game's own input handler reads skillId at +skills/input.unlock (sigdb capture): it must be the field's offset
    check(check_handler(n.input, true, 0x180).empty(), "27054986: the handler reads skillId at +0x180 = the reflection's offset");
    check(!check_handler(n.input, true, 0x190).empty(), "a handler that reads skillId elsewhere than the reflection says: refused");
    check(check_handler(n.input, false, 0).empty(), "no capture (the handler's pattern not found): the reflection alone decides");

    // Both reflected layouts: an attached client owns the authoritative input, even on a hosting process.
    client_owned(o.input);
    client_owned(n.input);
    KilnPlayersApi players = players_api();
    std::string write_why;

    // what an unlock request writes into a clientless entity's 1480-byte PlayerInput
    std::vector<uint8_t> in(n.input.size, 0xcc), before;
    const uint32_t v0 = 41;
    std::memcpy(in.data() + 0x188, &v0, sizeof v0);
    in[0x184] = 1;  // a stale unlearn flag
    before = in;
    write_unlock(in.data(), n.input, 0, 0xc01ee111, &players, 99, &write_why);
    uint32_t id = 0, v1 = 0;
    std::memcpy(&id, in.data() + 0x180, 4);
    std::memcpy(&v1, in.data() + 0x188, 4);
    size_t changed = 0;
    for (size_t i = 0; i < in.size(); ++i) changed += in[i] != before[i];
    check(id == 0xc01ee111 && in[0x184] == 0 && in[0x185] == 0 && v1 == v0 + 1 && changed == 4 + 1 + 1 + 1,
          "unlock (op 0): skillId written, unlearnSkill / resetAllSkills cleared, versionData +1, nothing else touched");
    write_unlock(in.data(), n.input, 2, 0, &players, 99, &write_why);
    std::memcpy(&v1, in.data() + 0x188, 4);
    check(in[0x185] == 1 && in[0x184] == 0 && v1 == v0 + 2, "reset (op 2): resetAllSkills set, a new version");

    // lab ops: UnlockedSkillNodes, PerkContainerNew, SlotSelection, PlayerState
    for (const Layout* L : {&o, &n})
        check(L->unlocked_why.empty() && L->unlocked.size == 2316 && L->unlocked.initialized == 0 && L->unlocked.ids == 4 &&
                  L->unlocked.levels == 0x804 && L->unlocked.slots == 256,
              "UnlockedSkillNodes 2316 B: initialized +0, knownSkillNodes +4, unlockLevel +0x804, 256 slots (both builds)");
    check(o.perks_why.empty() && o.perks.size == 2 && o.perks.at == 1 && n.perks.at == 1, "PerkContainerNew.unlockedPerks +1 (2 B)");
    check(o.hotbar_why.empty() && o.hotbar.size == 216 && o.hotbar.at == 0xc0 && n.hotbar.at == 0xc0,
          "SlotSelection.actionbarSlotSelection +0xc0 (216 B)");
    check(o.equip_why.empty() && n.equip_why.empty() && o.equip.at == 0 && o.equip.count == 20 && o.equip.stride == 8 &&
              o.equip.entity == 0 && o.equip.index == 4 && o.equip.size == 216,
          "SlotSelection.equipment: 20 InventorySlotId {entityId +0, slotIndex +4} of 8 B");
    check(o.equip.player_state == 96 && n.equip.player_state == 104,
          "op 8's player check: PlayerState 96 B on 26430253, 104 B on 27054986 (a 96 compiled in refused it there)");
    Shape perks = kNew;
    perks.perks_at = 0;  // a field that is not one byte where Kiln writes one: never written
    fake_types::Catalog odd = build(perks);
    odd.add_struct("keen::ecs::PerkContainerNew", 8, {fake_types::Field{"unlockedPerks", "keen::uint32", 4}});
    const Layout p = layout_of(odd);
    check(!p.perks_why.empty() && p.input_why.empty(), "an unlockedPerks that is not one byte: op 4 off, the rest on");

    // the game's own type tables of all five builds (argv[1]: the repository root)
    if (argc > 1)
        real_builds(argv[1]);
    else
        std::printf("SKIP the five builds' own type tables: pass the repository root\n");

    std::printf("game request: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
