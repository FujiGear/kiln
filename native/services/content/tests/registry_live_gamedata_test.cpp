// SPDX-License-Identifier: MIT
// kiln.content, host test (dev.32): the registry's live back-end over kiln.gamedata's entries, the buffs and abilities
// registries, on the one gamedata-section writer (registry_live.cpp bind_section, bind_section_scalar, bind_event_time) through
// its gd_* seams (content.h), on the real store, IR and composition and the repository's regmap rows (every build row ok:
// regmap_fixture.sh). registry_live_test.cpp's GdSectionFake stands in for gamedata_packs.cpp: a made-up buff record and an
// ability's events in the test arena.
//   - buffs.duration (a time) and buffs.stacking (an enum): write, read back, revert; a relative edit; a pack below the registry;
//     another writer after Kiln's layer (compare-before-write keeps its bytes); read-only fields refused;
//   - abilities.timing.release: the first spawn and every spawn at the same moment move together, a later spawn stays; a
//     relative edit; revert; kiln.gamedata is told after each flush (gd_section_written);
//   - an ability without the moment refuses that entry alone at an entry point, the whole change in a Manual transaction;
//   - without kiln.gamedata's entries in this world the registries refuse, named;
//   - dev.32 round 2: buffs.magnitude (the buff's one whole or fractional config, as perks.value), buffs.tick.interval (the time
//     config by the buff's Impact program, regmap "programs"), abilities.length (the first part's length);
//   - reg-abilities 2a: individual release times, impulse durations and pushes: read/write/revert, relative add, another mod's
//     live write of the same slot, and length changes refused;
//   - reg-abilities 2b: per-event flags and configs (absent reads null, targeted absence and not_exact refuse), and individual
//     list time edits taken out of the first timing moment (the first remaining event anchors it);
//   - review-abil: a whole element or list that leaves an event's absent config out is written (one that sets it is refused);
//     list rows the list binder refuses whole take no event out of a timing moment (another mod's moment stays applied); a moment
//     whose every event a list edit sets waits (no refusal, nothing written, reads null with the reason) and applies again once
//     the claim ends.
#define main registry_live_baseline_main
#include "registry_live_test.cpp"
#undef main
#include "services/kiln_registry_live.h"

namespace {
constexpr uint32_t BUFF = 0xcdbe9c80u, CAST = 0xabc0001u, TURN = 0xabc0002u, BURN = 0x748645cdu;
constexpr size_t BUFF_AT = 0x50000, CAST_AT = 0x51000, TURN_AT = 0x52000, BURN_AT = 0x53000;
// dev.32 round 2: a burn's record (its program the burn's, mapped in regmap/common/buffs.json "programs"): its fire damage per
// tick, a Sint32 config (its magnitude), and the time it waits before each tick (its tick interval); the rested buff's program
// is one Kiln does not map, and it holds no amount
constexpr size_t BURN_PROG = BURN_AT + 0x4c, BURN_DAMAGE = BURN_AT + 0x80, BURN_WAIT = BURN_AT + 0x90, BUFF_PROG = BUFF_AT + 0x4c;
// dev.32 R2d: two more of the burn's configs for its raw map (buffs.configs): a Sint32 no named field names, an enum config, and a
// buff reference (read, never written)
constexpr size_t BURN_EXTRA = BURN_AT + 0xa0, BURN_PUSH = BURN_AT + 0xa8, BURN_REF = BURN_AT + 0xb0;
// review of R2d: a second time config the burn carries, 0xe21b4b72 (the wait of the shock-like programs), 0.2 s; and the program of one
// of those (11dc1506-843b-4034-8d54-6a17dfc9682a, mapped to 0xe21b4b72), as a data pack may switch the burn to it
constexpr size_t BURN_SHOCK_WAIT = BURN_AT + 0xc0;
const uint8_t SHOCK_PROGRAM[16] = {0x11, 0xdc, 0x15, 0x06, 0x84, 0x3b, 0x40, 0x34, 0x8d, 0x54, 0x6a, 0x17, 0xdf, 0xc9, 0x68, 0x2a};
constexpr size_t CAST_LENGTH = CAST_AT + 0x100;
constexpr size_t IMPULSE0 = CAST_AT + 0x200, IMPULSE1 = CAST_AT + 0x240;
// reg-abilities 2b: a second payment, their masks, one own mana cost, and two buff events (only the first has an own duration).
constexpr size_t PAY1 = CAST_AT + 0x300, COST_MASK0 = CAST_AT + 0x310, COST_MASK1 = CAST_AT + 0x311, COST_MANA = CAST_AT + 0x318;
constexpr size_t BUFF_EVENT0 = CAST_AT + 0x340, BUFF_EVENT1 = CAST_AT + 0x360, BUFF_EVENT_DURATION = CAST_AT + 0x380;
// 51a10f44-8a11-46e4-90a1-ff5abd0b8b9b as registry_live_test.cpp's guid_text prints it (the bytes in memory order; kiln.content's
// game.cpp prints the game's keen::Guid layout, u32 u16 u16 little-endian, which tools/kfc's decode and regmap/common use)
const uint8_t BURN_PROGRAM[16] = {0x51, 0xa1, 0x0f, 0x44, 0x8a, 0x11, 0x46, 0xe4, 0x90, 0xa1, 0xff, 0x5a, 0xbd, 0x0b, 0x8b, 0x9b};
constexpr uint32_t GD_BUFFS = 16 + 4, GD_SEQUENCES = 16 + 3;
const uint8_t G5[16] = {5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5}, G6[16] = {6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6, 6};
// the cast's events (each a keen::Time at its address): the first spawn at 0.65 s with a payment at the same moment (another kind),
// a second spawn at 0.65 s (moves with the first), a third at 0.9 s (stays)
constexpr size_t SPAWN0 = CAST_AT + 0x00, PAY0 = CAST_AT + 0x20, SPAWN1 = CAST_AT + 0x40, SPAWN2 = CAST_AT + 0x60, TURN_SPAWN = TURN_AT;
// dev.32 J1b: the cast's first sound, visual effect, camera shake and noise (SpellTweaks' sequences edits)
constexpr size_t SFX0 = CAST_AT + 0x80, VFX0 = CAST_AT + 0xa0, SHAKE0 = CAST_AT + 0xc0, NOISE0 = CAST_AT + 0xe0;
int& g_written = g_gd_written;  // gd_section_written calls (registry_live_test.cpp's fake)
bool g_hooks = true;            // kiln.gamedata has the buff and the abilities in this world
bool g_no_replace_at_end = false;  // a game build whose buffs have no ReplaceAtEnd

std::shared_ptr<EnumInfo> apply_types() {
    auto en = std::make_shared<EnumInfo>();
    en->values = {{"Invalid", 0}, {"ResetTime", 1}, {"ReplaceAtEnd", 2}, {"Replace", 3}};
    if (g_no_replace_at_end) std::erase_if(en->values, [](const auto& v) { return v.first == "ReplaceAtEnd"; });
    return en;
}
std::shared_ptr<EnumInfo> slot_types() {
    auto en = std::make_shared<EnumInfo>();
    en->values = {{"Food", 0}, {"Buff", 1}, {"Debuff", 2}, {"Rested", 3}, {"TerrainDebuff", 4}};
    return en;
}
Field time_field() {
    Field f;
    f.bytes = 8, f.vt = KILN_CV_TIME, f.is_signed = true, f.writable = true, f.type_name = "keen::Time";
    return f;
}
GdValueSlot slot(uintptr_t addr, Field f, uint32_t kind, uint32_t id, int32_t field) {
    GdValueSlot s;
    s.addr = addr, s.f = std::move(f), s.kind = kind, s.id = id, s.field = field;
    return s;
}

void gd_sections();
void gd_world() {
    world();
    g_written = 0;
    gd_sections();
    mem<uint8_t>(BUFF_AT + 4, 3), mem<uint8_t>(BUFF_AT + 5, 1), mem<int64_t>(BUFF_AT + 8, 10'000'000'000ll), mem<uint8_t>(BUFF_AT + 0x4a, 1);
    for (size_t at : {SPAWN0, PAY0, SPAWN1}) mem<int64_t>(at, 650'000'000ll);
    mem<int64_t>(SPAWN2, 900'000'000ll);
    for (size_t at : {SFX0, SHAKE0, NOISE0}) mem<int64_t>(at, 650'000'000ll);
    mem<int64_t>(VFX0, 630'000'000ll);
    mem<int64_t>(TURN_SPAWN, 200'000'000ll);
    for (int i = 0; i < 16; ++i) mem<uint8_t>(BURN_PROG + i, BURN_PROGRAM[i]), mem<uint8_t>(BUFF_PROG + i, G5[i]);
    mem<int32_t>(BURN_DAMAGE, 3), mem<int64_t>(BURN_WAIT, 900'000'000ll), mem<int64_t>(CAST_LENGTH, 2'083'000'000ll);
    for (size_t i = 0; i < 2; ++i) {
        const size_t at = i ? IMPULSE1 : IMPULSE0;
        mem<int64_t>(at, 300'000'000ll), mem<int64_t>(at + 8, i ? 400'000'000ll : 200'000'000ll);
        for (size_t k = 0; k < 6; ++k) mem<float>(at + 16 + k * 4, static_cast<float>(k + 1 + i * 3));
    }
    mem<int64_t>(PAY1, 700'000'000ll), mem<uint8_t>(COST_MASK0, 0x85), mem<uint8_t>(COST_MASK1, 0x42), mem<int32_t>(COST_MANA, 100);
    mem<int64_t>(BUFF_EVENT0, 400'000'000ll), mem<int64_t>(BUFF_EVENT1, 600'000'000ll), mem<int64_t>(BUFF_EVENT_DURATION, 5'000'000'000ll);
    mem<int32_t>(BURN_EXTRA, 7), mem<uint8_t>(BURN_PUSH, 1), mem<int64_t>(BURN_SHOCK_WAIT, 200'000'000ll);
}

// kiln.gamedata's buffs and sequences sections in this world, as gamedata_packs.cpp gives them to the one writer (the
// gamedata-section fake of registry_live_test.cpp): the buff by its 32-bit id, the abilities by their GUID, the cast's moments
void gd_sections() {
    GdSectionFake& B = g_gd_sections[KILN_GD_BUFFS];
    GdSectionFake& S = g_gd_sections[KILN_GD_SEQUENCES];
    B = GdSectionFake{}, S = GdSectionFake{};
    if (!g_hooks) return;  // no such entries in this world
    Entry buff;
    buff.id = BUFF, buff.addr = A(BUFF_AT), buff.name = "buff_cdbe9c80";
    B.entries["buff:cdbe9c80"] = buff;
    B.slots[{BUFF, "defaultLifeTime"}] = slot(A(BUFF_AT + 8), time_field(), GD_BUFFS, BUFF, 1);
    Field apply;
    apply.bytes = 1, apply.vt = KILN_CV_INT, apply.enum_kind = KILN_CONTENT_ENUM, apply.en = apply_types(), apply.writable = true;
    B.slots[{BUFF, "applyType"}] = slot(A(BUFF_AT + 5), apply, GD_BUFFS, BUFF, 2);
    Field kind;
    kind.bytes = 1, kind.vt = KILN_CV_INT, kind.enum_kind = KILN_CONTENT_ENUM, kind.en = slot_types(), kind.writable = true;
    B.slots[{BUFF, "slot"}] = slot(A(BUFF_AT + 4), kind, GD_BUFFS, BUFF, 3);
    Field prog;
    prog.bytes = 16, prog.vt = KILN_CV_GUID, prog.ref = true, prog.writable = true, prog.type_name = "keen::ImpactProgramReference";
    B.slots[{BUFF, "impact"}] = slot(A(BUFF_PROG), prog, GD_BUFFS, BUFF, 4);
    B.shown[BUFF] = "none";  // the rested buff holds no amount
    Entry burn;
    burn.id = BURN, burn.addr = A(BURN_AT), burn.name = "buff_748645cd";
    B.entries["buff:748645cd"] = burn;
    B.slots[{BURN, "impact"}] = slot(A(BURN_PROG), prog, GD_BUFFS, BURN, 4);
    Field dmg;
    dmg.bytes = 4, dmg.vt = KILN_CV_INT, dmg.is_signed = true, dmg.writable = true, dmg.type_name = "keen::sint32";
    B.slots[{BURN, "impactValues.0xfe2ff8bc"}] = slot(A(BURN_DAMAGE), dmg, GD_BUFFS, BURN, 5);
    B.shown[BURN] = "impactValues.0xfe2ff8bc";
    B.slots[{BURN, "impactValues.0x765574f2"}] = slot(A(BURN_WAIT), time_field(), GD_BUFFS, BURN, 6);
    B.slots[{BURN, "impactValues.0x33333333"}] = slot(A(BURN_EXTRA), dmg, GD_BUFFS, BURN, 8);
    Field push;
    push.bytes = 1, push.vt = KILN_CV_INT, push.enum_kind = KILN_CONTENT_ENUM, push.writable = true;
    push.en = std::make_shared<EnumInfo>(), push.en->values = {{"None", 0}, {"Small", 1}, {"Big", 2}};
    B.slots[{BURN, "impactValues.0xe5254945"}] = slot(A(BURN_PUSH), push, GD_BUFFS, BURN, 9);
    B.slots[{BURN, "impactValues.0x5adb2644"}] = slot(A(BURN_REF), prog, GD_BUFFS, BURN, 10);
    B.slots[{BURN, "impactValues.0xe21b4b72"}] = slot(A(BURN_SHOCK_WAIT), time_field(), GD_BUFFS, BURN, 11);
    Entry cast, turn;
    cast.id = CAST, cast.addr = A(CAST_AT), cast.name = "Fire_Cast";
    turn.id = TURN, turn.addr = A(TURN_AT), turn.name = "Turn";
    S.entries[guid_text(G5)] = cast, S.entries[guid_text(G6)] = turn;
    S.slots[{CAST, "subSequences[0].length"}] = slot(A(CAST_LENGTH), time_field(), GD_SEQUENCES, CAST, 11);  // its own field index (J1b's events take 7-10)
    S.events[{CAST, "keen::actor::SpawnEntityEvent"}] = {slot(A(SPAWN0), time_field(), GD_SEQUENCES, CAST, 4),
                                                         slot(A(SPAWN1), time_field(), GD_SEQUENCES, CAST, 5)};
    S.events[{TURN, "keen::actor::SpawnEntityEvent"}] = {slot(A(TURN_SPAWN), time_field(), GD_SEQUENCES, TURN, 4)};
    S.events[{CAST, "keen::actor::PayUsageCost"}] = {slot(A(PAY0), time_field(), GD_SEQUENCES, CAST, 6)};
    S.events[{CAST, "keen::SfxNotifierEvent"}] = {slot(A(SFX0), time_field(), GD_SEQUENCES, CAST, 7)};
    S.events[{CAST, "keen::VfxNotifierEvent"}] = {slot(A(VFX0), time_field(), GD_SEQUENCES, CAST, 8)};
    S.events[{CAST, "keen::actor::CameraShakeEvent"}] = {slot(A(SHAKE0), time_field(), GD_SEQUENCES, CAST, 9)};
    S.events[{CAST, "keen::actor::TriggerNoiseEvent"}] = {slot(A(NOISE0), time_field(), GD_SEQUENCES, CAST, 10)};
    // gd_event_slots above holds only the first moment; gd_variant_slots sees every event in the game's order.
    const std::string releases = "subSequences[0].events[keen::actor::SpawnEntityEvent";
    S.lists[{CAST, releases + "#*]"}] = 3;
    for (size_t i = 0; i < 3; ++i)
        S.slots[{CAST, releases + "#" + std::to_string(i) + "].time"}] = slot(A(i == 0 ? SPAWN0 : i == 1 ? SPAWN1 : SPAWN2), time_field(), GD_SEQUENCES, CAST, 20 + i);
    const std::string impulses = "subSequences[0].events[keen::actor::ImpulseEvent";
    S.lists[{CAST, impulses + "#*]"}] = 2;
    Field push_value;
    push_value.bytes = 4, push_value.vt = KILN_CV_FLOAT, push_value.writable = true;
    for (size_t i = 0; i < 2; ++i) {
        const size_t at = i ? IMPULSE1 : IMPULSE0;
        const std::string prefix = impulses + "#" + std::to_string(i) + "].";
        S.slots[{CAST, prefix + "time"}] = slot(A(at), time_field(), GD_SEQUENCES, CAST, 30 + i * 8);
        S.slots[{CAST, prefix + "duration"}] = slot(A(at + 8), time_field(), GD_SEQUENCES, CAST, 31 + i * 8);
        size_t k = 0;
        for (const char* vector : {"orientedImpulse", "uprightImpulse"})
            for (const char* axis : {"x", "y", "z"}) {
                S.slots[{CAST, prefix + vector + "." + axis}] = slot(A(at + 16 + k * 4), push_value, GD_SEQUENCES, CAST, 32 + i * 8 + k);
                ++k;
            }
    }
    const std::string costs = "subSequences[0].events[keen::actor::PayUsageCost";
    S.lists[{CAST, costs + "#*]"}] = 2;
    Field mask;
    mask.bytes = 1, mask.vt = KILN_CV_INT, mask.writable = true, mask.enum_kind = KILN_CONTENT_FLAGS;
    mask.en = std::make_shared<EnumInfo>();
    mask.en->values = {{"Stamina", 0}, {"Mana", 1}, {"FuelAmount", 2}, {"FuelCharges", 3}, {"SpecialAbility", 4}};
    for (size_t i = 0; i < 2; ++i) {
        const std::string prefix = costs + "#" + std::to_string(i) + "].";
        S.slots[{CAST, prefix + "time"}] = slot(A(i ? PAY1 : PAY0), time_field(), GD_SEQUENCES, CAST, 50 + i * 2);
        S.slots[{CAST, prefix + "ignoreCostMask"}] = slot(A(i ? COST_MASK1 : COST_MASK0), mask, GD_SEQUENCES, CAST, 51 + i * 2);
        for (const char* id : {"0x727d7f78", "0xaf236ece", "0xc8492400", "0xe99aaff8", "0x2de5f1f5"})
            if (i == 0 && std::string(id) == "0xaf236ece") S.slots[{CAST, prefix + "impactValues." + id}] = slot(A(COST_MANA), dmg, GD_SEQUENCES, CAST, 54);
            else S.absent.insert({CAST, prefix + "impactValues." + id});
    }
    const std::string buffs = "subSequences[0].events[keen::actor::ApplyBuffEvent";
    S.lists[{CAST, buffs + "#*]"}] = 2;
    for (size_t i = 0; i < 2; ++i) {
        const std::string prefix = buffs + "#" + std::to_string(i) + "].";
        S.slots[{CAST, prefix + "time"}] = slot(A(i ? BUFF_EVENT1 : BUFF_EVENT0), time_field(), GD_SEQUENCES, CAST, 55 + i);
        if (i == 0) S.slots[{CAST, prefix + "impactValues.0xbee6d4a9"}] = slot(A(BUFF_EVENT_DURATION), time_field(), GD_SEQUENCES, CAST, 57);
        else S.absent.insert({CAST, prefix + "impactValues.0xbee6d4a9"});
    }
    S.events[{CAST, "keen::actor::ApplyBuffEvent"}] = {slot(A(BUFF_EVENT0), time_field(), GD_SEQUENCES, CAST, 55)};
}

void install_hooks(RegistryLive& in) {
    g_no_replace_at_end = false;
    in.ids["abilities|game:fire_cast"] = guid_text(G5), in.ids["abilities|game:turn"] = guid_text(G6);
    in.nums["buffs|game:buff_cdbe9c80"] = BUFF, in.nums["buffs|game:buff_748645cd"] = BURN;
    for (const char* f : {"buffs.duration", "buffs.stacking", "buffs.kind", "abilities.timing.release", "abilities.timing.cost", "abilities.timing.hit",
                          "abilities.timing.sound", "abilities.timing.effect", "abilities.timing.shake", "abilities.timing.noise",
                          "buffs.magnitude", "buffs.tick.interval", "abilities.length", "abilities.releases", "abilities.impulses", "abilities.costs", "abilities.buffs", "abilities.timing.buff", "buffs.configs"})
        in.decoded.insert(f);
}

registry::BaseModel gd_base() {
    registry::BaseModel b = base();
    registry::BaseModel::Entry buff, cast, turn;
    buff.id = "game:buff_cdbe9c80";
    buff.fields["duration"] = registry::Value::number(10), buff.fields["stacking"] = registry::Value::text("refresh");
    buff.fields["kind"] = registry::Value::text("rested"), buff.fields["saved"] = registry::Value::boolean(true);
    b.registries["buffs"].push_back(buff);
    registry::BaseModel::Entry burn;
    burn.id = "game:buff_748645cd";
    burn.fields["duration"] = registry::Value::number(1), burn.fields["stacking"] = registry::Value::text("refresh");
    burn.fields["magnitude"] = registry::Value::number(3), burn.fields["tick.interval"] = registry::Value::number(0.9);
    // dev.32 R2d: the raw map as the model gives it ({kind, value[, values]} per key) and its keys that are a named field's place
    auto cell = [](const char* kind, registry::Value v, std::vector<std::string> names = {}) {
        registry::Value c;
        c.kind = registry::Value::Struct, c.keys = {"kind", "value"}, c.list = {registry::Value::text(kind), std::move(v)};
        if (!names.empty()) {
            std::vector<registry::Value> vs;
            for (const auto& n : names) vs.push_back(registry::Value::text(n));
            c.keys.push_back("values"), c.list.push_back(registry::Value::of_list(std::move(vs)));
        }
        return c;
    };
    registry::Value configs;
    configs.kind = registry::Value::Struct;
    configs.keys = {"0x33333333", "0x5adb2644", "0x765574f2", "0xe21b4b72", "0xe5254945", "0xfe2ff8bc"};
    configs.list = {cell("sint32", registry::Value::integer(7)), cell("reference", registry::Value::text("11ba3313-8166-481a-933f-000000000001")),
                    cell("time", registry::Value::number(0.9)), cell("time", registry::Value::number(0.2)),
                    cell("enum", registry::Value::text("Small"), {"None", "Small", "Big"}), cell("sint32", registry::Value::integer(3))};
    burn.fields["configs"] = configs;
    burn.covers = {{"configs.0xfe2ff8bc", "magnitude"}, {"configs.0x765574f2", "tick.interval"}};
    b.registries["buffs"].push_back(burn);
    b.registries["buffs"][0].fields["configs"] = registry::Value{};  // the rested buff (first): a map without keys
    b.registries["buffs"][0].fields["configs"].kind = registry::Value::Struct;
    cast.id = "game:fire_cast";
    cast.fields["timing.release"] = registry::Value::number(0.65), cast.fields["timing.cost"] = registry::Value::number(0.65);
    for (const char* f : {"timing.sound", "timing.shake", "timing.noise"}) cast.fields[f] = registry::Value::number(0.65);
    cast.fields["timing.effect"] = registry::Value::number(0.63);
    cast.fields["length"] = registry::Value::number(2.083);
    using registry::Value;
    auto time = [](double t) {
        Value el; el.kind = Value::Struct, el.keys = {"time"}, el.list = {Value::number(t)}; return el;
    };
    cast.fields["releases"] = Value::of_list({time(0.65), time(0.65), time(0.9)});
    std::vector<Value> impulses;
    for (size_t i = 0; i < 2; ++i) {
        Value el;
        el.kind = Value::Struct;
        el.keys = {"duration", "oriented.x", "oriented.y", "oriented.z", "time", "upright.x", "upright.y", "upright.z"};
        el.list = {Value::number(i ? 0.4 : 0.2), Value::number(1 + i * 3), Value::number(2 + i * 3), Value::number(3 + i * 3),
                   Value::number(0.3), Value::number(4 + i * 3), Value::number(5 + i * 3), Value::number(6 + i * 3)};
        impulses.push_back(std::move(el));
    }
    cast.fields["impulses"] = Value::of_list(std::move(impulses));
    auto object = [](const std::map<std::string, Value>& fields) {
        Value el; el.kind = Value::Struct;
        for (const auto& [key, value] : fields) el.keys.push_back(key), el.list.push_back(value);
        return el;
    };
    cast.fields["costs"] = Value::of_list({
        object({{"fuel", {}}, {"fuelCharges", {}}, {"ignore", Value::of_list({Value::text("stamina"), Value::text("fuel")})},
                {"mana", Value::integer(100)}, {"specialAbility", {}}, {"stamina", {}}, {"time", Value::number(0.65)}}),
        object({{"fuel", {}}, {"fuelCharges", {}}, {"ignore", Value::of_list({Value::text("mana")})},
                {"mana", {}}, {"specialAbility", {}}, {"stamina", {}}, {"time", Value::number(0.7)}})});
    cast.fields["buffs"] = Value::of_list({object({{"duration", Value::number(5)}, {"time", Value::number(0.4)}}),
                                          object({{"duration", {}}, {"time", Value::number(0.6)}})});
    cast.fields["timing.buff"] = Value::number(0.4);
    b.registries["abilities"].push_back(cast);
    turn.id = "game:turn";
    turn.fields["timing.release"] = registry::Value::number(0.2);
    b.registries["abilities"].push_back(turn);
    return b;
}

// stage() of registry_live_test.cpp with the gamedata hooks and entries
void gd_stage(const std::vector<PackFile>& files) {
    const registry::Schema& sc = registry_schema();
    std::vector<registry::ModInput> mods;
    for (const RegistrySection& s : registry_sections(files, sc)) {
        auto it = std::find_if(mods.begin(), mods.end(), [&](const registry::ModInput& m) { return m.id == s.mod; });
        if (it == mods.end()) mods.push_back({}), it = mods.end() - 1, it->id = s.mod;
        for (auto& b : s.batches) it->batches.push_back(b);
        for (auto& r : s.refused) it->refused.push_back(r);
    }
    RegistryLive in;
    in.schema = std::make_shared<const registry::Schema>(sc);
    in.on_world_thread = [](uint32_t) { return true; };
    in.regmap = g_regmap;
    in.base = gd_base();
    in.mods = mods;
    in.result = registry::compose(sc, in.base, {}, mods);
    in.report = [](const registry::Result& r, bool) { g_last_report = r, ++g_reports; };
    install_hooks(in);
    registry_live_install(std::move(in));
}
void gd_fresh(const std::vector<PackFile>& files = {}) {
    gd_world();
    gd_stage(files);
    registry_live_world_begin();
    apply_registry_files(files);
}

std::string doc_of(const std::string& mod, const std::string& edits) { return "{\"ir\":1,\"mod\":\"" + mod + "\",\"stage\":\"alter\",\"edits\":" + edits + "}"; }
uint64_t begin_change(KilnOwner owner, const std::string& mod, const std::string& edits, uint32_t point = 4) {
    uint64_t h = 0;
    RegistryLiveReply reply;
    check(registry_live_begin(owner, mod, point, &h) == KILN_OK, "begin");
    check(registry_live_submit(owner, h, doc_of(mod, edits), &reply, nullptr) == KILN_OK, "submit");
    return h;
}
std::string read(const std::string& reg, const std::string& id, const std::string& field) {
    std::string v;
    return registry_live_read(reg, id, field, &v) == KILN_OK ? v : "ERR";
}
const std::string buff = R"("registry":"buffs","select":"game:buff_cdbe9c80",)";
const std::string cast = R"("registry":"abilities","select":"game:fire_cast",)";

void buff_duration_read_write_revert() {
    gd_fresh();
    RegistryLiveReply reply;
    check(read("buffs", "game:buff_cdbe9c80", "duration") == "10.0", "buffs.duration reads the record's time in seconds: " + read("buffs", "game:buff_cdbe9c80", "duration"));
    const int before = g_written;
    const auto h = begin_change(71, "a", "[{" + buff + R"("field":"duration","op":{"mul":2}}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(BUFF_AT + 8) == 20'000'000'000ll, "a relative edit writes 20 s in the game's nanoseconds");
    check(g_written > before, "kiln.gamedata is told after the flush (its buff mirror follows)");
    check(read("buffs", "game:buff_cdbe9c80", "duration") == "20.0", "read back through the registry");
    check(at<uint8_t>(BUFF_AT + 5) == 1 && at<uint8_t>(BUFF_AT + 4) == 3, "the record's other members are untouched");
    registry_live_revert(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Reverted && at<int64_t>(BUFF_AT + 8) == 10'000'000'000ll, "revert puts the game's time back");
}

void buff_stacking_enum() {
    gd_fresh();
    RegistryLiveReply reply;
    check(read("buffs", "game:buff_cdbe9c80", "stacking") == "\"refresh\"", "stacking reads ResetTime as refresh");
    const auto h = begin_change(71, "a", "[{" + buff + R"("field":"stacking","op":"replace"}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<uint8_t>(BUFF_AT + 5) == 3, "replace is the game's Replace (3)");
    const auto k = begin_change(72, "b", "[{" + buff + R"("field":"stacking","op":"keep"}])");
    registry_live_commit(72, k, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<uint8_t>(BUFF_AT + 5) == 0, "keep is the game's Invalid (0); the later change wins");
    registry_live_revert(72, k, &reply);
    check(at<uint8_t>(BUFF_AT + 5) == 3, "reverting the later change restores the earlier one");
    registry_live_revert(71, h, &reply);
    check(at<uint8_t>(BUFF_AT + 5) == 1, "and the game's");
    uint64_t bad = 0;
    RegistryLiveReply r2;
    check(registry_live_begin(73, "c", 4, &bad) == KILN_OK, "begin");
    registry_live_submit(73, bad, doc_of("c", "[{" + buff + R"("field":"kind","op":"food"}])"), &r2, nullptr);
    check(r2.accepted == 0 && at<uint8_t>(BUFF_AT + 4) == 3, "buffs.kind is read-only: refused, nothing written");
    registry_live_revert(73, bad, &r2);
}

void buff_pack_below_and_foreign_writer() {
    gd_fresh();
    RegistryLiveReply reply;
    // kiln.gamedata's own pack layer (an older path) on the same slot sets 12 s; the registry's relative edit composes over it
    uint8_t b[8];
    const int64_t twelve = 12'000'000'000ll;
    std::memcpy(b, &twelve, 8);
    set_owner_label(PACK, "pack oldbuffs");
    store_put(PACK, kPackSeq, GD_BUFFS, BUFF, 1, -1, A(BUFF_AT + 8), 8, b, "oldbuffs: content/a.json");
    std::string ferr;
    store_flush(&ferr);
    check(at<int64_t>(BUFF_AT + 8) == twelve, "the pack's 12 s");
    const auto h = begin_change(71, "a", "[{" + buff + R"("field":"duration","op":{"add":3}}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(BUFF_AT + 8) == 15'000'000'000ll, "registry +3 s over the pack's 12 s");
    mem<int64_t>(BUFF_AT + 8, 99'000'000'000ll);  // another writer after Kiln's layer
    registry_live_revert(71, h, &reply);
    check(at<int64_t>(BUFF_AT + 8) == 99'000'000'000ll, "compare-before-write: a revert keeps another writer's bytes");
}

void ability_release_moves_the_moment() {
    gd_fresh();
    RegistryLiveReply reply;
    check(read("abilities", "game:fire_cast", "timing.release") == "0.65", "timing.release reads the first spawn's time: " + read("abilities", "game:fire_cast", "timing.release"));
    const int before = g_written;
    const auto h = begin_change(71, "a", "[{" + cast + R"("field":"timing.release","op":0.45}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(SPAWN0) == 450'000'000ll && at<int64_t>(SPAWN1) == 450'000'000ll,
          "the first spawn and the spawn at the same moment move to 0.45 s");
    check(at<int64_t>(SPAWN2) == 900'000'000ll && at<int64_t>(PAY0) == 650'000'000ll, "a later spawn and an event of another kind stay");
    check(g_written > before, "kiln.gamedata is told after the flush (it keeps the events sorted)");
    check(read("abilities", "game:fire_cast", "timing.release") == "0.45", "read back");
    const auto m = begin_change(72, "b", "[{" + cast + R"("field":"timing.release","op":{"mul":2}}])");
    registry_live_commit(72, m, &reply);
    check(at<int64_t>(SPAWN0) == 900'000'000ll && at<int64_t>(SPAWN1) == 900'000'000ll, "a later relative edit composes on 0.45 for the whole moment");
    registry_live_revert(72, m, &reply);
    registry_live_revert(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Reverted && at<int64_t>(SPAWN0) == 650'000'000ll && at<int64_t>(SPAWN1) == 650'000'000ll,
          "revert puts both back");
    const auto c = begin_change(73, "c", "[{" + cast + R"("field":"timing.cost","op":0.5}])");
    registry_live_commit(73, c, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(PAY0) == 500'000'000ll && at<int64_t>(SPAWN0) == 650'000'000ll,
          "timing.cost moves the payment alone");
    registry_live_revert(73, c, &reply);
}

// dev.32 J1b (review-j1's write-first list): the notifier and noise moments SpellTweaks edits by kiln.gamedata paths are registry
// fields: each moves its own event alone, reads back and reverts; the other kinds stay
void ability_sound_effect_shake_and_noise_moments() {
    gd_fresh();
    RegistryLiveReply reply;
    const std::pair<const char*, size_t> moments[] = {{"timing.sound", SFX0}, {"timing.effect", VFX0}, {"timing.shake", SHAKE0}, {"timing.noise", NOISE0}};
    int n = 80;
    for (const auto& [field, addr] : moments) {
        const std::string was = read("abilities", "game:fire_cast", field);
        check(was == (addr == VFX0 ? "0.63" : "0.65"), std::string(field) + " reads its first event's time: " + was);
        const auto h = begin_change(n, "a", "[{" + cast + R"("field":")" + field + R"(","op":0.4}])");
        registry_live_commit(n, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(addr) == 400'000'000ll, std::string(field) + " moves its event to 0.4 s");
        for (const auto& [other, oaddr] : moments)
            if (oaddr != addr) check(at<int64_t>(oaddr) == (oaddr == VFX0 ? 630'000'000ll : 650'000'000ll), std::string(field) + " leaves " + other + " alone");
        check(at<int64_t>(SPAWN0) == 650'000'000ll && at<int64_t>(PAY0) == 650'000'000ll, std::string(field) + " leaves the spawn and the payment alone");
        check(read("abilities", "game:fire_cast", field) == "0.4", std::string(field) + " reads back");
        registry_live_revert(n, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Reverted && at<int64_t>(addr) == (addr == VFX0 ? 630'000'000ll : 650'000'000ll), std::string(field) + " reverts");
        ++n;
    }
    // the turn has none of them: refused for that entry alone at an entry point, read as null
    check(read("abilities", "game:turn", "timing.sound") == "null", "an ability without a sound reads null: " + read("abilities", "game:turn", "timing.sound"));
}

void ability_without_the_moment_refuses_that_entry() {
    gd_fresh();
    RegistryLiveReply reply;
    const std::string all = R"([{"registry":"abilities","select":"game:*","field":"timing.cost","op":0.3}])";
    const auto manual = begin_change(70, "m", all, 4);
    registry_live_commit(70, manual, &reply);
    check(reply.outcome == RegistryLiveOutcome::Refused && at<int64_t>(PAY0) == 650'000'000ll, "a Manual transaction stays all-or-nothing");
    const auto h = begin_change(71, "a", all, 2);
    check(registry_live_commit(71, h, &reply) == KILN_OK && reply.outcome == RegistryLiveOutcome::Applied && reply.accepted == 1 && reply.refused == 1,
          "an entry point applies the ability that has the moment and refuses the other");
    check(at<int64_t>(PAY0) == 300'000'000ll, "the cast's payment moved");
    check(reply.reason.find("no such moment") != std::string::npos, "the refusal says why in Kiln words: " + reply.reason);
    registry_live_revert(71, h, &reply);
}

// registry trial merge: on the one gamedata-section writer an ability without an event of the kind has no value of the field
// (only some abilities have one), as a creature without a component: a read of it in a world is null, as its base reads it, never
// an unreadable field that fails a mod's whole pass; a read of one that has it still reads its time
void ability_without_the_moment_reads_null() {
    gd_fresh();
    std::string v;
    check(registry_live_read("abilities", "game:turn", "timing.cost", &v) == KILN_OK && v == "null", "the turn has no payment: null (" + v + ")");
    check(read("abilities", "game:fire_cast", "timing.cost") == "0.65", "the cast's payment reads its time");
}

void data_section_binds_at_world_load() {
    g_files = {{"a/content/spells.json", R"({"registry":{"alter":[
        {"registry":"abilities","select":"game:fire_cast","field":"timing.release","op":0.45},
        {"registry":"buffs","select":"game:buff_cdbe9c80","field":"duration","op":30}]}})"}};
    const auto files = files_of({{"a", "a/content/spells.json"}});
    gd_fresh(files);
    check(at<int64_t>(SPAWN0) == 450'000'000ll && at<int64_t>(SPAWN1) == 450'000'000ll && at<int64_t>(BUFF_AT + 8) == 30'000'000'000ll,
          "a data pack's registry section binds both registries at world load");
    g_files["a/content/spells.json"] = "{}";
    apply_registry_files(files);
    check(at<int64_t>(SPAWN0) == 650'000'000ll && at<int64_t>(BUFF_AT + 8) == 10'000'000'000ll, "a reload without the section leaves nothing behind");
    g_files.clear();
}

// registry-followups 1 over dev.32's registries: kiln.gamedata's own code layer (gamedata_api.cpp: "<label>: buffs buff_<id>.<path>",
// "<label>: sequences <name>.<path>") on a buff's or an ability's slot is named in Kiln words, never the game's entry and member.
void gamedata_code_writers_in_kiln_words() {
    g_files = {{"m/content/a.json", R"({"registry":{"alter":[
        {"registry":"buffs","select":"game:buff_cdbe9c80","field":"duration","op":{"mul":2}},
        {"registry":"abilities","select":"game:fire_cast","field":"timing.release","op":0.45}]}})"}};
    const auto files = files_of({{"m", "m/content/a.json"}});
    gd_fresh(files);
    set_owner_label(45, "mod spelltweaks");
    const int64_t nine = 9'000'000'000ll, half = 500'000'000ll;
    uint8_t b[8];
    std::memcpy(b, &nine, 8);
    check(store_put(45, next_code_seq(), GD_BUFFS, BUFF, 1, -1, A(BUFF_AT + 8), 8, b, "mod spelltweaks: buffs buff_cdbe9c80.defaultLifeTime"), "code layer on the buff");
    std::memcpy(b, &half, 8);
    check(store_put(45, next_code_seq(), GD_SEQUENCES, CAST, 4, -1, A(SPAWN0), 8, b, "mod spelltweaks: sequences Fire_Cast.events[SpawnEntityEvent#0].time"),
          "code layer on the cast");
    store_flush(nullptr);
    apply_registry_files(files);
    for (const auto& [ref, place] : {std::pair{registry::FieldRef{"buffs", "game:buff_cdbe9c80", "duration"}, "spelltweaks: buffs[game:buff_cdbe9c80].duration"},
                                     std::pair{registry::FieldRef{"abilities", "game:fire_cast", "timing.release"}, "spelltweaks: abilities[game:fire_cast].timing.release"}}) {
        const auto row = json_field(ref);
        registry::json code;
        for (const auto& w : row["writers"])
            if (w["kind"] == "code") code = w;
        check(!code.is_null() && code["who"] == place && code["mod"] == "spelltweaks", "the mod and the Kiln place: " + row["writers"].dump());
        check(row.dump().find("defaultLifeTime") == std::string::npos && row.dump().find("SpawnEntityEvent") == std::string::npos &&
                  row.dump().find("Fire_Cast") == std::string::npos,
              "no game entry or member name in the row: " + row.dump());
    }
    g_files.clear();
}

// review of dev.32 (P45): a stacking value this build's buffs lack is refused in Kiln words: the field, never the game's value
void buff_stacking_value_missing_names_the_kiln_field() {
    gd_fresh();
    g_no_replace_at_end = true;  // a build whose buffs have no ReplaceAtEnd: the slot's enum as kiln.gamedata gives it then
    g_gd_sections[KILN_GD_BUFFS].slots[{BUFF, "applyType"}].f.en = apply_types();
    RegistryLiveReply reply;
    const auto h = begin_change(71, "a", "[{" + buff + R"("field":"stacking","op":"replaceAtEnd"}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Refused && at<uint8_t>(BUFF_AT + 5) == 1, "refused, nothing written: " + reply.reason);
    check(reply.reason.find("\"replaceAtEnd\" is not a value of buffs.stacking on this game build") != std::string::npos,
          "the refusal names the Kiln field: " + reply.reason);
    check(reply.reason.find("ReplaceAtEnd") == std::string::npos, "never the game's value: " + reply.reason);
}

// review of dev.32 (P17, P44): every event of a moment is the field's slot. A write of the second spawn that fails takes the
// whole change back (never a moment moved in part reported applied), named by the Kiln field; another writer on it after Kiln's
// layer is named by the Kiln field too.
void ability_moment_is_written_whole() {
    gd_fresh();
    RegistryLiveReply reply;
    const auto h = begin_change(71, "a", "[{" + cast + R"("field":"timing.release","op":0.45}])");
    g_fail_addrs = {A(SPAWN1)};
    registry_live_commit(71, h, &reply);
    g_fail_addrs.clear();
    check(reply.outcome == RegistryLiveOutcome::Refused && at<int64_t>(SPAWN0) == 650'000'000ll && at<int64_t>(SPAWN1) == 650'000'000ll,
          "a moment written in part is rolled back whole: " + reply.reason + " (" + std::to_string(at<int64_t>(SPAWN0)) + ")");
    check(reply.reason.find("abilities[game:fire_cast].timing.release") != std::string::npos, "the failure names the Kiln field: " + reply.reason);
    g_files = {{"a/content/spells.json", R"({"registry":{"alter":[{"registry":"abilities","select":"game:fire_cast","field":"timing.release","op":0.45}]}})"}};
    const auto files = files_of({{"a", "a/content/spells.json"}});
    gd_fresh(files);
    check(at<int64_t>(SPAWN1) == 450'000'000ll, "the pack moves the moment");
    mem<int64_t>(SPAWN1, 777'000'000ll);  // another writer on the second spawn
    apply_registry_files(files);           // a pack reload
    check(at<int64_t>(SPAWN1) == 777'000'000ll, "the other writer's value stays");
    check(reported("abilities[game:fire_cast].timing.release was written by another writer after Kiln's layer"), "the skipped row names the Kiln field");
    const auto c = begin_change(72, "b", "[{" + cast + R"("field":"timing.release","op":0.4}])");
    registry_live_commit(72, c, &reply);
    check(reply.outcome == RegistryLiveOutcome::Skipped, "a change over the moment another writer holds part of is skipped, never applied in part: " +
                                                             std::string(reply.outcome == RegistryLiveOutcome::Applied ? "Applied" : "other"));
    g_files.clear();
}

// review-int (the registry trial merge x LOOT-2): a re-authored pass's turn, prepared off the world tick and landed in one flush
// (registry_live_prepare, registry_live_install_turn), tells kiln.gamedata after that flush as every other write of the live
// back-end does (gd_section_written: an ability's events sorted again, the buff mirror following the game's records, the
// modified list for the content sync). The landing flushed without it: a Registry.Reauthor pass that moved an ability's moment
// left the events list out of the game's order, and one that changed a buff left Kiln's copy of the buffs behind.
void a_reauthored_turn_tells_gamedata_after_its_flush() {
    gd_fresh();
    RegistryLiveReply reply;
    const auto h = begin_change(71, "a", "[{" + cast + R"("field":"timing.release","op":0.45},{)" + buff + R"("field":"duration","op":20}])", 2);
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(SPAWN0) == 450'000'000ll && at<int64_t>(BUFF_AT + 8) == 20'000'000'000ll,
          "the pass's first turn: the moment at 0.45 s, the buff 20 s");
    const int before = g_written;
    uint64_t ticket = 0;
    uint32_t stale = 0;
    const std::string next = "[{" + cast + R"("field":"timing.release","op":0.3},{)" + buff + R"("field":"duration","op":25}])";
    check(registry_live_prepare({{71, "a", KILN_REGISTRY_LIVE_WORLD_LOAD, doc_of("a", next)}}, {{71, h}}, registry_live_epoch(), &ticket, &stale) == KILN_OK && stale == 0,
          "the re-authored pass's turn is prepared");
    std::vector<RegistryLiveReply> replies;
    std::vector<uint64_t> handles;
    check(registry_live_install_turn(ticket, 0, &replies, &handles, &stale) == KILN_OK && stale == 0 && replies.size() == 2 &&
              replies[0].outcome == RegistryLiveOutcome::Applied && replies[1].outcome == RegistryLiveOutcome::Reverted,
          "and lands in one step");
    check(at<int64_t>(SPAWN0) == 300'000'000ll && at<int64_t>(SPAWN1) == 300'000'000ll && at<int64_t>(SPAWN2) == 900'000'000ll &&
              at<int64_t>(BUFF_AT + 8) == 25'000'000'000ll,
          "the moment moved to 0.3 s, the buff 25 s");
    check(g_written > before, "kiln.gamedata is told after the landed turn's flush (" + std::to_string(g_written - before) + " times)");
    registry_live_revert(71, handles.empty() ? 0 : handles[0], &reply);
    check(at<int64_t>(SPAWN0) == 650'000'000ll && at<int64_t>(BUFF_AT + 8) == 10'000'000'000ll, "its revert puts the game's values back");
}

// dev.32 round 2: buffs.magnitude is the buff's one whole or fractional config (as perks.value): the burn's fire damage per tick, a
// Sint32 (whole numbers only: a fraction is refused with not_exact, never rounded); the rested buff holds none: null, refused alone
const std::string burn = R"("registry":"buffs","select":"game:buff_748645cd",)";
double num(const std::string& v) {
    try { return std::stod(v); } catch (...) { return -12345; }
}
void buff_magnitude_read_write_revert() {
    gd_fresh();
    RegistryLiveReply reply;
    check(num(read("buffs", "game:buff_748645cd", "magnitude")) == 3, "the burn's magnitude reads its fire damage: " + read("buffs", "game:buff_748645cd", "magnitude"));
    const auto h = begin_change(71, "a", "[{" + burn + R"("field":"magnitude","op":{"mul":2}}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int32_t>(BURN_DAMAGE) == 6, "a relative edit writes 6 into the Sint32 config: " + reply.reason);
    check(num(read("buffs", "game:buff_748645cd", "magnitude")) == 6, "read back");
    check(at<int64_t>(BURN_WAIT) == 900'000'000ll, "the burn's other configs are untouched");
    registry_live_revert(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Reverted && at<int32_t>(BURN_DAMAGE) == 3, "revert puts the game's 3 back");
    const auto f = begin_change(72, "b", "[{" + burn + R"("field":"magnitude","op":2.5}])");
    registry_live_commit(72, f, &reply);
    check(reply.outcome == RegistryLiveOutcome::Refused && at<int32_t>(BURN_DAMAGE) == 3 && reply.reason.find("not_exact: ") != std::string::npos,
          "a fraction on a whole-number amount is refused, never rounded: " + reply.reason);
    registry_live_revert(72, f, &reply);
    std::string v;
    check(registry_live_read("buffs", "game:buff_cdbe9c80", "magnitude", &v) == KILN_OK && v == "null", "the rested buff holds no amount: null (" + v + ")");
    const auto r = begin_change(73, "c", "[{" + buff + R"("field":"magnitude","op":5}])");
    registry_live_commit(73, r, &reply);
    check(reply.outcome == RegistryLiveOutcome::Refused && reply.reason.find("has no value") != std::string::npos, "an edit of it is refused, said so: " + reply.reason);
    registry_live_revert(73, r, &reply);
}

// dev.32 round 2: buffs.tick.interval is the time config the buff's Impact program waits on between ticks (regmap "programs", by the
// program's GUID the record holds): the burn's; a buff whose program Kiln does not map, or whose record does not carry the time,
// has none (null; refused for that buff alone at an entry point)
void buff_tick_interval_by_program() {
    gd_fresh();
    RegistryLiveReply reply;
    check(read("buffs", "game:buff_748645cd", "tick.interval") == "0.9", "the burn's tick interval reads its wait: " + read("buffs", "game:buff_748645cd", "tick.interval"));
    const auto h = begin_change(71, "a", "[{" + burn + R"("field":"tick.interval","op":0.5}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(BURN_WAIT) == 500'000'000ll, "0.5 s in the game's nanoseconds: " + reply.reason);
    check(at<int32_t>(BURN_DAMAGE) == 3, "the damage stays");
    registry_live_revert(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Reverted && at<int64_t>(BURN_WAIT) == 900'000'000ll, "revert");
    std::string v;
    check(registry_live_read("buffs", "game:buff_cdbe9c80", "tick.interval", &v) == KILN_OK && v == "null", "a program Kiln does not map: null (" + v + ")");
    const std::string all = R"([{"registry":"buffs","select":"game:*","field":"tick.interval","op":{"mul":2}}])";
    const auto e = begin_change(72, "b", all, 2);
    check(registry_live_commit(72, e, &reply) == KILN_OK && reply.outcome == RegistryLiveOutcome::Applied && reply.accepted == 1 && reply.refused == 1,
          "an entry point doubles the burn's interval and refuses the other buff alone");
    check(at<int64_t>(BURN_WAIT) == 1'800'000'000ll && reply.reason.find("has no number to change here") != std::string::npos,
          "a relative edit has no number to change on the other buff (as on a creature without a value): " + reply.reason);
    registry_live_revert(72, e, &reply);
    const auto a = begin_change(73, "c", R"([{"registry":"buffs","select":"game:*","field":"tick.interval","op":0.4}])", 2);
    check(registry_live_commit(73, a, &reply) == KILN_OK && reply.accepted == 1 && reply.refused == 1 && at<int64_t>(BURN_WAIT) == 400'000'000ll &&
              reply.reason.find("this buff has no value of this field") != std::string::npos,
          "an absolute edit: the binder refuses the other buff alone, in Kiln words: " + reply.reason);
    registry_live_revert(73, a, &reply);
    g_gd_sections[KILN_GD_BUFFS].absent.insert({BURN, "impactValues.0x765574f2"});  // a burn record without its own wait
    check(registry_live_read("buffs", "game:buff_748645cd", "tick.interval", &v) == KILN_OK && v == "null", "a record without the time: null (" + v + ")");
}

// dev.32 R2d: buffs.configs, the raw map, on the one gamedata-section writer: a key's own config written, read back, reverted; a
// fraction on a whole-number config refused (not_exact); an enum config by its game name; a reference read, never written; a key
// the buff does not carry refused (that buff alone at an entry point); the whole map read with the live values
void buff_raw_map_key_read_write_revert() {
    gd_fresh();
    RegistryLiveReply reply;
    check(num(read("buffs", "game:buff_748645cd", "configs.0x33333333")) == 7, "a key reads its config: " + read("buffs", "game:buff_748645cd", "configs.0x33333333"));
    const auto h = begin_change(71, "a", "[{" + burn + R"("field":"configs.0x33333333","op":{"add":2}}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int32_t>(BURN_EXTRA) == 9, "a relative edit of a Sint32 config writes 9: " + reply.reason);
    check(num(read("buffs", "game:buff_748645cd", "configs.0x33333333")) == 9, "read back");
    const auto whole = registry::json::parse(read("buffs", "game:buff_748645cd", "configs"), nullptr, false);
    check(whole.is_object() && whole["0x33333333"]["value"] == 9 && whole["0x33333333"]["kind"] == "sint32" && whole["0xfe2ff8bc"]["value"] == 3 &&
              whole["0xe5254945"]["value"] == "Small" && whole["0xe5254945"]["values"].size() == 3,
          "the whole map reads each key's live value with its kind: " + whole.dump());
    check(whole["0xfe2ff8bc"].value("field", "") == "magnitude" && whole["0x765574f2"].value("field", "") == "tick.interval" &&
              !whole["0x33333333"].contains("field"),
          "review: a key that is a named field's place says which (\"field\"); a key of its own says none: " + whole.dump());
    check(at<int32_t>(BURN_DAMAGE) == 3 && at<int64_t>(BURN_WAIT) == 900'000'000ll && at<uint8_t>(BURN_PUSH) == 1, "the buff's other configs are untouched");
    registry_live_revert(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Reverted && at<int32_t>(BURN_EXTRA) == 7, "revert puts the game's 7 back");
    const auto f = begin_change(72, "b", "[{" + burn + R"("field":"configs.0x33333333","op":7.5}])");
    registry_live_commit(72, f, &reply);
    check(reply.outcome == RegistryLiveOutcome::Refused && at<int32_t>(BURN_EXTRA) == 7 && reply.reason.find("not_exact: ") != std::string::npos,
          "a fraction on a whole-number config is refused, never rounded: " + reply.reason);
    registry_live_revert(72, f, &reply);
    const auto e = begin_change(73, "c", "[{" + burn + R"("field":"configs.0xe5254945","op":"Big"}])");
    registry_live_commit(73, e, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<uint8_t>(BURN_PUSH) == 2 && read("buffs", "game:buff_748645cd", "configs.0xe5254945") == "\"Big\"",
          "an enum config takes the game's value name: " + reply.reason);
    registry_live_revert(73, e, &reply);
    check(at<uint8_t>(BURN_PUSH) == 1, "and reverts");
    for (const auto& [edit, word] : {std::pair{R"("field":"configs.0x5adb2644","op":"x"})", "read, not written"},
                                     std::pair{R"("field":"configs.0xe5254945","op":"Huge"})", "configs.0xe5254945"},
                                     std::pair{R"("field":"configs.0x44444444","op":1})", "carries no config 0x44444444"}}) {
        uint64_t x = 0;
        RegistryLiveReply r2;
        check(registry_live_begin(74, "d", 4, &x) == KILN_OK, "begin");
        registry_live_submit(74, x, doc_of("d", "[{" + burn + edit + "]"), &r2, nullptr);
        registry_live_commit(74, x, &r2);
        check(r2.outcome != RegistryLiveOutcome::Applied && r2.reason.find(word) != std::string::npos, std::string("refused, said so: ") + r2.reason);
        registry_live_revert(74, x, &r2);
    }
    check(at<uint8_t>(BURN_PUSH) == 1, "nothing of the refused edits was written");
    const auto all = begin_change(75, "e", R"([{"registry":"buffs","select":"game:*","field":"configs.0x33333333","op":8}])", 2);
    check(registry_live_commit(75, all, &reply) == KILN_OK && reply.accepted == 1 && reply.refused == 1 && at<int32_t>(BURN_EXTRA) == 8 &&
              reply.reason.find("carries no config") != std::string::npos,
          "an entry point sets the burn's key and refuses the buff without it alone: " + reply.reason);
    registry_live_revert(75, all, &reply);
    std::string v;
    check(registry_live_read("buffs", "game:buff_cdbe9c80", "configs.0x33333333", &v) == KILN_OK && v == "null", "a key the buff does not carry reads null (" + v + ")");
    check(registry_live_read("buffs", "game:buff_cdbe9c80", "configs", &v) == KILN_OK && v == "{}", "a buff without configs: an empty map (" + v + ")");
}

// dev.32 R2d: a key that is the buff's magnitude is that field: one slot, one chain, both orders; later wins, the report names both
void buff_raw_map_key_is_its_named_field() {
    for (const bool raw_first : {false, true}) {
        gd_fresh();
        RegistryLiveReply reply;
        const std::string named = "[{" + burn + R"("field":"magnitude","op":5}])", raw = "[{" + burn + R"("field":"configs.0xfe2ff8bc","op":6}])";
        const auto first = begin_change(71, raw_first ? "r" : "n", raw_first ? raw : named);
        registry_live_commit(71, first, &reply);
        check(reply.outcome == RegistryLiveOutcome::Applied, "the first edit: " + reply.reason);
        const auto second = begin_change(72, raw_first ? "n" : "r", raw_first ? named : raw);
        registry_live_commit(72, second, &reply);
        const int32_t later = raw_first ? 5 : 6, earlier = raw_first ? 6 : 5;
        check(reply.outcome == RegistryLiveOutcome::Applied && at<int32_t>(BURN_DAMAGE) == later, "the later edit wins on the one config: " + std::to_string(at<int32_t>(BURN_DAMAGE)));
        check(num(read("buffs", "game:buff_748645cd", "magnitude")) == later && num(read("buffs", "game:buff_748645cd", "configs.0xfe2ff8bc")) == later,
              "both names read the one value");
        registry_live_publish();  // the landed change's registry.json (built off the world tick otherwise)
        const auto row = json_field({"buffs", "game:buff_748645cd", "magnitude"});
        size_t regs = 0, raws = 0;
        for (const auto& w : row["writers"])
            if (w["kind"] == "registry") ++regs, raws += w.value("rawMap", "") == "configs.0xfe2ff8bc";
        bool key_row = false;
        const auto doc = registry::report_json(registry_schema(), g_last_report, {});
        for (const auto& r : doc.at("fields"))
            key_row = key_row || r.at("field") == "configs.0xfe2ff8bc";
        check(regs == 2 && raws == 1 && !key_row,
              "registry.json: the magnitude's one row holds both writers, the raw one with its key; no row of the key: " + row.dump());
        registry_live_revert(72, second, &reply);
        check(at<int32_t>(BURN_DAMAGE) == earlier, "reverting the later edit leaves the earlier one's value");
        registry_live_revert(71, first, &reply);
        check(at<int32_t>(BURN_DAMAGE) == 3, "and then the game's");
    }
}

// review of R2d: the base says which raw keys are a named field's place from the game's own records (the burn's program waits on
// 0x765574f2, its one amount is 0xfe2ff8bc); a data pack can switch a buff's program (kiln.gamedata "impact") or give it another
// amount, so in a world the named field can sit at another key. A raw key's edit is never written into another config, a key and a
// named field never both write one config, and a key reads its own config.
void buff_raw_map_key_after_a_pack_moved_the_named_field() {
    gd_fresh();
    RegistryLiveReply reply;
    for (int i = 0; i < 16; ++i) mem<uint8_t>(BURN_PROG + i, SHOCK_PROGRAM[i]);  // a pack switched the burn to a shock-like program
    const auto a = begin_change(71, "r", "[{" + burn + R"("field":"configs.0x765574f2","op":0.5}])");
    registry_live_commit(71, a, &reply);
    check(at<int64_t>(BURN_SHOCK_WAIT) == 200'000'000ll, "a raw edit of 0x765574f2 is never written into 0xe21b4b72 (the moved tick interval): " +
                                                         std::to_string(at<int64_t>(BURN_SHOCK_WAIT)));
    check(reply.outcome == RegistryLiveOutcome::Refused && at<int64_t>(BURN_WAIT) == 900'000'000ll && reply.reason.find("configs.0x765574f2") != std::string::npos,
          "...it is refused for this buff, named (loud, never a guess): " + reply.reason);
    registry_live_revert(71, a, &reply);
    check(read("buffs", "game:buff_748645cd", "tick.interval") == "0.2", "the tick interval follows the record's program: " + read("buffs", "game:buff_748645cd", "tick.interval"));
    check(read("buffs", "game:buff_748645cd", "configs.0x765574f2") == "0.9", "a key the base calls the tick interval reads its own config, not the moved field's: " +
                                                                                  read("buffs", "game:buff_748645cd", "configs.0x765574f2"));
    const auto whole = registry::json::parse(read("buffs", "game:buff_748645cd", "configs"), nullptr, false);
    check(whole.is_object() && whole["0x765574f2"]["value"] == 0.9 && whole["0xe21b4b72"]["value"] == 0.2 && !whole["0x765574f2"].contains("field"),
          "the whole map reads each config as it is, the moved field's old key no longer marked as it: " + whole.dump());
    for (const bool named_first : {true, false}) {
        gd_fresh();
        for (int i = 0; i < 16; ++i) mem<uint8_t>(BURN_PROG + i, SHOCK_PROGRAM[i]);
        const std::string named = "[{" + burn + R"("field":"tick.interval","op":0.5}])", raw = "[{" + burn + R"("field":"configs.0xe21b4b72","op":0.3}])";
        const auto first = begin_change(72, named_first ? "n" : "r", named_first ? named : raw);
        registry_live_commit(72, first, &reply);
        const auto second = begin_change(73, named_first ? "r" : "n", named_first ? raw : named);
        registry_live_commit(73, second, &reply);
        // one config, one writer: the named field's (the stable tier); the raw key at its place is refused, named
        check(at<int64_t>(BURN_SHOCK_WAIT) == 500'000'000ll, std::string(named_first ? "named first" : "raw first") +
                                                             ": the named field writes its config, the raw key at its place does not: " + std::to_string(at<int64_t>(BURN_SHOCK_WAIT)));
        check(read("buffs", "game:buff_748645cd", "configs.0xe21b4b72") == "0.5" && read("buffs", "game:buff_748645cd", "tick.interval") == "0.5",
              "both names read the one value");
        registry_live_publish();
        const auto doc = registry::report_json(registry_schema(), g_last_report, {});
        bool refused_key = false;
        for (const auto& r : doc.at("refused"))
            refused_key = refused_key || (r.value("reason", "").find("configs.0xe21b4b72 is buffs.tick.interval") != std::string::npos);
        check(refused_key, "registry.json refuses the raw key, naming the field whose place it is in this world: " + doc.at("refused").dump());
        registry_live_revert(73, second, &reply);
        registry_live_revert(72, first, &reply);
        check(at<int64_t>(BURN_SHOCK_WAIT) == 200'000'000ll && at<int64_t>(BURN_WAIT) == 900'000'000ll, "and the game's values come back");
    }
    gd_fresh();
    g_gd_sections[KILN_GD_BUFFS].shown[BURN] = "several";  // a pack gave the burn a second amount: no one magnitude in this world
    check(num(read("buffs", "game:buff_748645cd", "configs.0xfe2ff8bc")) == 3, "the key the base calls the magnitude reads its own config: " +
                                                                              read("buffs", "game:buff_748645cd", "configs.0xfe2ff8bc"));
    check(registry::json::parse(read("buffs", "game:buff_748645cd", "configs"), nullptr, false).is_object(), "and the whole map reads");
    g_gd_sections[KILN_GD_BUFFS].shown[BURN] = "impactValues.0xfe2ff8bc";
}

// dev.32 round 2: abilities.length is the first part's length, read at each start
void ability_length_read_write_revert() {
    gd_fresh();
    RegistryLiveReply reply;
    check(read("abilities", "game:fire_cast", "length") == "2.083", "the cast's length: " + read("abilities", "game:fire_cast", "length"));
    const auto h = begin_change(71, "a", "[{" + cast + R"("field":"length","op":1.5}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(CAST_LENGTH) == 1'500'000'000ll, "1.5 s: " + reply.reason);
    check(at<int64_t>(SPAWN0) == 650'000'000ll, "the events stay");
    registry_live_revert(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Reverted && at<int64_t>(CAST_LENGTH) == 2'083'000'000ll, "revert");
}

// reg-abilities 2a: one event list plus the impulse's duration and float vector component.
struct AbilityLeafCase {
    const char* field;
    size_t at;
    bool time;
    double before, written;
};
const AbilityLeafCase ability_leaves[] = {
    {"releases[2].time", SPAWN2, true, 0.9, 0.75},
    {"impulses[1].duration", IMPULSE1 + 8, true, 0.4, 0.5},
    {"impulses[1].upright.y", IMPULSE1 + 32, false, 8.0, 10.0},
};
bool ability_leaf_is(const AbilityLeafCase& leaf, double want) {
    return leaf.time ? at<int64_t>(leaf.at) == std::llround(want * 1e9) : at<float>(leaf.at) == static_cast<float>(want);
}
std::string ability_edit(const char* field, const std::string& op) {
    return "[{" + cast + "\"field\":\"" + field + "\",\"op\":" + op + "}]";
}
// abil-range (owner: no arbitrary caps): timing.<kind> and length take any duration the game's keen::Time holds, 0 to
// 9223372036 s (signed 64-bit nanoseconds in whole seconds; was 600): above 600 s is written, reads back and reverts, set and
// relative (the eventTime binder's own range check over the value below); the top value converts without overflow; a negative
// time and one past the top are refused and write nothing.
void ability_timing_and_length_take_any_game_duration() {
    constexpr int64_t kTopNs = 9'223'372'036'000'000'000ll;  // 9223372036 s, below INT64_MAX (9223372036.854775807 s)
    struct Case {
        const char* field;
        const char* op;
        size_t at;
        int64_t ns;
        double reads;
    };
    const Case ok[] = {
        {"timing.release", "3600", SPAWN0, 3'600'000'000'000ll, 3600},
        {"timing.release", "{\"mul\":1000}", SPAWN0, 650'000'000'000ll, 650},
        {"timing.release", "9223372036", SPAWN0, kTopNs, 9223372036.0},
        {"length", "86400", CAST_LENGTH, 86'400'000'000'000ll, 86400},
        {"length", "{\"add\":3600}", CAST_LENGTH, 3'602'083'000'000ll, 3602.083},
        {"length", "9223372036", CAST_LENGTH, kTopNs, 9223372036.0},
    };
    int n = 90;
    for (const auto& c : ok) {
        gd_fresh();
        const int64_t was = at<int64_t>(c.at);
        RegistryLiveReply reply;
        const auto h = begin_change(n, "a", ability_edit(c.field, c.op));
        registry_live_commit(n, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(c.at) == c.ns,
              std::string(c.field) + " " + c.op + " is written in the game's nanoseconds: " + reply.reason);
        if (c.at == SPAWN0) check(at<int64_t>(SPAWN1) == c.ns && at<int64_t>(SPAWN2) == 900'000'000ll, "the moment moves whole, a later spawn stays");
        check(num(read("abilities", "game:fire_cast", c.field)) == c.reads, std::string(c.field) + " reads back: " + read("abilities", "game:fire_cast", c.field));
        registry_live_revert(n, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Reverted && at<int64_t>(c.at) == was, std::string(c.field) + " " + c.op + " reverts");
        ++n;
    }
    const std::pair<const char*, const char*> refused[] = {
        {"timing.release", "-0.5"}, {"length", "-1"}, {"timing.release", "9223372037"}, {"length", "9223372037"}, {"length", "{\"mul\":1e10}"},
    };
    for (const auto& [field, op] : refused) {
        gd_fresh();
        uint64_t h = 0;
        RegistryLiveReply sub, reply;
        check(registry_live_begin(n, "b", 4, &h) == KILN_OK, "begin");
        registry_live_submit(n, h, doc_of("b", ability_edit(field, op)), &sub, nullptr);
        registry_live_commit(n, h, &reply);
        check((sub.accepted == 0 || reply.outcome == RegistryLiveOutcome::Refused) && at<int64_t>(SPAWN0) == 650'000'000ll &&
                  at<int64_t>(SPAWN1) == 650'000'000ll && at<int64_t>(CAST_LENGTH) == 2'083'000'000ll,
              std::string(field) + " " + op + " is refused and writes nothing: " + reply.reason);
        registry_live_revert(n, h, &reply);
        ++n;
    }
}

void ability_list_leaf_write_read_revert() {
    for (const auto& leaf : ability_leaves) {
        gd_fresh();
        check(std::abs(num(read("abilities", "game:fire_cast", leaf.field)) - leaf.before) < 1e-8, std::string(leaf.field) + " reads its own event: " + read("abilities", "game:fire_cast", leaf.field));
        RegistryLiveReply reply;
        const int before = g_written;
        const auto h = begin_change(71, "a", ability_edit(leaf.field, std::to_string(leaf.written)));
        registry_live_commit(71, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Applied && ability_leaf_is(leaf, leaf.written), std::string(leaf.field) + " writes: " + reply.reason);
        check(std::abs(num(read("abilities", "game:fire_cast", leaf.field)) - leaf.written) < 1e-8, std::string(leaf.field) + " reads back");
        check(at<int64_t>(SPAWN0) == 650'000'000ll && at<int64_t>(IMPULSE0 + 8) == 200'000'000ll && at<float>(IMPULSE0 + 32) == 5,
              "the earlier events keep their values");
        check(g_written > before, "gamedata is told after the write (time writes keep events sorted)");
        registry_live_revert(71, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Reverted && ability_leaf_is(leaf, leaf.before), std::string(leaf.field) + " reverts");
        check(std::abs(num(read("abilities", "game:fire_cast", leaf.field)) - leaf.before) < 1e-8, std::string(leaf.field) + " reads the reverted value");
    }
}
void ability_list_leaf_relative_add() {
    for (const auto& leaf : ability_leaves) {
        gd_fresh();
        RegistryLiveReply reply;
        const auto h = begin_change(71, "a", ability_edit(leaf.field, R"({"add":0.125})"));
        registry_live_commit(71, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Applied && ability_leaf_is(leaf, leaf.before + 0.125), std::string(leaf.field) + " adds over its live value: " + reply.reason);
        registry_live_revert(71, h, &reply);
        check(ability_leaf_is(leaf, leaf.before), "relative add reverts");
    }
}
void ability_list_leaf_foreign_live_write() {
    for (const auto& leaf : ability_leaves) {
        gd_fresh();
        RegistryLiveReply reply;
        const auto first = begin_change(71, "a", ability_edit(leaf.field, std::to_string(leaf.written)));
        registry_live_commit(71, first, &reply);
        check(reply.outcome == RegistryLiveOutcome::Applied, "the first mod writes: " + reply.reason);
        const auto second = begin_change(72, "b", ability_edit(leaf.field, R"({"add":0.125})"));
        registry_live_commit(72, second, &reply);
        check(reply.outcome == RegistryLiveOutcome::Applied && ability_leaf_is(leaf, leaf.written + 0.125), "another mod's live add composes on the same slot: " + reply.reason);
        registry_live_revert(71, first, &reply);
        check(ability_leaf_is(leaf, leaf.before + 0.125), "removing the first mod keeps the foreign live add");
        registry_live_revert(72, second, &reply);
        check(ability_leaf_is(leaf, leaf.before), "removing the foreign mod restores the game");
    }
}
void ability_list_length_changes_refused() {
    for (const char* list : {"releases", "impulses"}) {
        gd_fresh();
        RegistryLiveReply reply;
        const auto h = begin_change(71, "a", "[{" + cast + "\"field\":\"" + list + R"(","list":"clear"}])");
        registry_live_commit(71, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Refused && reply.reason.find("keeps its " + std::string(list)) != std::string::npos,
              std::string(list) + " refuses a different length: " + reply.reason);
        check(at<int64_t>(SPAWN2) == 900'000'000ll && at<int64_t>(IMPULSE1 + 8) == 400'000'000ll && at<float>(IMPULSE1 + 32) == 8,
              "a refused length change writes nothing");
    }
}

// reg-abilities 2b: flags use the element row's names (fuel is FuelAmount, not Fuel); unknown bits stay as the game has them.
void ability_event_flags_write_read_revert() {
    for (size_t i = 0; i < 2; ++i) {
        gd_fresh();
        const std::string field = "costs[" + std::to_string(i) + "].ignore";
        const std::string original = i ? R"(["mana"])" : R"(["stamina","fuel"])";
        check(read("abilities", "game:fire_cast", field) == original, "flags read the element row's Kiln names: " + read("abilities", "game:fire_cast", field));
        RegistryLiveReply reply;
        const auto h = begin_change(71, "a", ability_edit(field.c_str(), R"(["fuel","specialAbility"])"));
        registry_live_commit(71, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Applied && at<uint8_t>(i ? COST_MASK1 : COST_MASK0) == (i ? 0x54 : 0x94), "flags write the named bits and preserve unknown ones: " + reply.reason);
        check(read("abilities", "game:fire_cast", field) == R"(["fuel","specialAbility"])", "flags read back");
        check(at<int32_t>(COST_MANA) == 100, "untouched own cost stays, absent costs do not prevent a mask edit");
        registry_live_revert(71, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Reverted && at<uint8_t>(i ? COST_MASK1 : COST_MASK0) == (i ? 0x42 : 0x85), "mask reverts");
        check(read("abilities", "game:fire_cast", field) == original, "reverted mask reads back");
    }
}
void ability_event_configs_absent_and_present() {
    gd_fresh();
    check(read("abilities", "game:fire_cast", "costs[1].mana") == "null", "an absent per-event cost reads null: " + read("abilities", "game:fire_cast", "costs[1].mana"));
    check(read("abilities", "game:fire_cast", "buffs[1].duration") == "null", "an absent buff time reads null");
    check(read("abilities", "game:fire_cast", "costs[0].mana") == "100", "another element's own cost reads normally");
    RegistryLiveReply reply;
    const auto h = begin_change(71, "a", "[{" + cast + R"("field":"costs[0].mana","op":{"add":-25}},{)" + cast + R"("field":"buffs[0].duration","op":8}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int32_t>(COST_MANA) == 75 && at<int64_t>(BUFF_EVENT_DURATION) == 8'000'000'000ll, "own costs and buff times write without touching absent leaves: " + reply.reason);
    check(read("abilities", "game:fire_cast", "costs[0].mana") == "75" && std::abs(num(read("abilities", "game:fire_cast", "buffs[0].duration")) - 8) < 1e-8, "configs read back");
    registry_live_revert(71, h, &reply);
    check(at<int32_t>(COST_MANA) == 100 && at<int64_t>(BUFF_EVENT_DURATION) == 5'000'000'000ll, "configs revert");
}
void ability_event_absent_config_edit_refused() {
    for (const char* field : {"costs[1].mana", "costs[*].mana", "buffs[1].duration"}) {
        gd_fresh();
        RegistryLiveReply reply;
        const auto h = begin_change(71, "a", ability_edit(field, "3"));
        registry_live_commit(71, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Refused && reply.reason.find("has no value of this field") != std::string::npos,
              std::string(field) + " refuses this entry because an addressed event has no value: " + reply.reason);
        check(reply.reason.find("impactValues") == std::string::npos && reply.reason.find("0xaf236ece") == std::string::npos, "absence is explained in Kiln words");
        check(at<int32_t>(COST_MANA) == 100 && at<int64_t>(BUFF_EVENT_DURATION) == 5'000'000'000ll, "the entry is not written in part");
    }
}
// review-abil: a whole element or a whole list names only the leaves it holds. An event's config it leaves out (as the model
// composes it: the event keeps none) does not refuse it; one it gives a value is still refused for the entry.
void ability_event_whole_element_leaves_absent_configs_out() {
    gd_fresh();
    RegistryLiveReply reply;
    auto h = begin_change(71, "a", "[{" + cast + R"("field":"costs[1]","op":{"set":{"time":0.8,"ignore":["fuel"]}}},{)" + cast +
                                       R"("field":"buffs[1]","op":{"set":{"time":0.5}}}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(PAY1) == 800'000'000ll && at<uint8_t>(COST_MASK1) == 0x44 &&
          at<int64_t>(BUFF_EVENT1) == 500'000'000ll, "whole elements without the events' absent configs are written: " + reply.reason);
    check(read("abilities", "game:fire_cast", "costs[1].mana") == "null" && read("abilities", "game:fire_cast", "buffs[1].duration") == "null",
          "the events still have no configs of their own");
    check(at<int32_t>(COST_MANA) == 100 && at<int64_t>(BUFF_EVENT_DURATION) == 5'000'000'000ll, "the other events keep theirs");
    registry_live_revert(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Reverted && at<int64_t>(PAY1) == 700'000'000ll && at<uint8_t>(COST_MASK1) == 0x42 &&
          at<int64_t>(BUFF_EVENT1) == 600'000'000ll, "the whole elements revert");
    gd_fresh();
    h = begin_change(71, "a", "[{" + cast + R"("field":"buffs","list":{"replace":[{"time":0.45,"duration":6},{"time":0.65}]}}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(BUFF_EVENT0) == 450'000'000ll && at<int64_t>(BUFF_EVENT_DURATION) == 6'000'000'000ll &&
          at<int64_t>(BUFF_EVENT1) == 650'000'000ll, "a whole list without an event's absent config is written: " + reply.reason);
    registry_live_revert(71, h, &reply);
    check(at<int64_t>(BUFF_EVENT0) == 400'000'000ll && at<int64_t>(BUFF_EVENT_DURATION) == 5'000'000'000ll && at<int64_t>(BUFF_EVENT1) == 600'000'000ll,
          "the whole list reverts");
    gd_fresh();
    h = begin_change(71, "a", ability_edit("buffs[1]", R"({"set":{"time":0.5,"duration":3}})"));
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Refused && reply.reason.find("buffs[1].duration") != std::string::npos &&
          reply.reason.find("has no value of this field") != std::string::npos, "a whole element that gives an absent config a value is refused: " + reply.reason);
    check(at<int64_t>(BUFF_EVENT1) == 600'000'000ll && at<int64_t>(BUFF_EVENT_DURATION) == 5'000'000'000ll, "nothing of it is written");
}
void ability_event_config_not_exact() {
    gd_fresh();
    const std::string path = "subSequences[0].events[keen::actor::ApplyBuffEvent#0].impactValues.0xbee6d4a9";
    auto& f = g_gd_sections[KILN_GD_SEQUENCES].slots[{CAST, path}].f;
    f.bytes = 4, f.vt = KILN_CV_INT, f.is_signed = true;
    mem<int32_t>(BUFF_EVENT_DURATION, 5);
    RegistryLiveReply reply;
    const auto h = begin_change(71, "a", ability_edit("buffs[0].duration", "0.5"));
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Refused && reply.reason.find("not_exact:") != std::string::npos && reply.reason.find("buffs[0].duration") != std::string::npos,
          "a whole-number config refuses a fraction by the indexed Kiln name: " + reply.reason);
    check(at<int32_t>(BUFF_EVENT_DURATION) == 5, "not_exact leaves the whole value alone");
}
void ability_event_time_claim_excludes_only_that_event() {
    for (size_t index : {0u, 1u, 2u}) {
        gd_fresh();
        RegistryLiveReply reply;
        const std::string field = "releases[" + std::to_string(index) + "].time";
        const auto h = begin_change(71, "a", "[{" + cast + R"("field":"timing.release","op":{"add":-0.15}},{)" + cast + "\"field\":\"" + field + R"(","op":{"add":0.1}}])");
        registry_live_commit(71, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Applied, "a moment and one claimed event are accepted: " + reply.reason);
        check(at<int64_t>(SPAWN0) == (index == 0 ? 750'000'000ll : 500'000'000ll) && at<int64_t>(SPAWN1) == (index == 1 ? 750'000'000ll : 500'000'000ll) &&
              at<int64_t>(SPAWN2) == (index == 2 ? 1'000'000'000ll : 900'000'000ll), "only the claimed event is taken out of the first moment; relative list ops use the value below the registry");
        check(std::abs(num(read("abilities", "game:fire_cast", "timing.release")) - 0.5) < 1e-8, "the moment reads its first remaining slot");
        registry_live_revert(71, h, &reply);
        check(at<int64_t>(SPAWN0) == 650'000'000ll && at<int64_t>(SPAWN1) == 650'000'000ll && at<int64_t>(SPAWN2) == 900'000'000ll, "both names revert");
    }
    gd_fresh();
    RegistryLiveReply reply;
    const auto h = begin_change(71, "a", "[{" + cast + R"("field":"timing.release","op":0.5},{)" + cast + R"("field":"releases[0]","op":{"set":{"time":0.8}}}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(SPAWN0) == 800'000'000ll && at<int64_t>(SPAWN1) == 500'000'000ll, "a whole-element edit claims its time too: " + reply.reason);
    registry_live_revert(71, h, &reply);
}
// review-abil (coordinator decision): a moment whose every event a list edit sets stays active and writes nothing, reads null with
// the reason, and applies again when a claim ends (no refusal, no switch-off, no world restart).
void ability_event_time_all_claimed_moment_waits() {
    for (const bool replace : {false, true}) {
        const std::string list_edit = replace ? R"("field":"releases","list":{"replace":[{"time":0.4},{"time":0.5},{"time":0.6}]})"
                                              : R"("field":"releases[*].time","op":0.4)";
        gd_fresh();
        RegistryLiveReply reply;
        const auto h = begin_change(71, "a", "[{" + cast + R"("field":"timing.release","op":0.3},{)" + cast + list_edit + "}]");
        registry_live_commit(71, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Applied, "a moment with every event claimed waits instead of refusing the change: " + reply.reason);
        check(at<int64_t>(SPAWN0) == 400'000'000ll && at<int64_t>(SPAWN1) == (replace ? 500'000'000ll : 400'000'000ll) &&
              at<int64_t>(SPAWN2) == (replace ? 600'000'000ll : 400'000'000ll), "the list edit sets every release; the moment writes none");
        check(read("abilities", "game:fire_cast", "timing.release") == "null", "the waiting moment reads null: " + read("abilities", "game:fire_cast", "timing.release"));
        registry_live_revert(71, h, &reply);
        check(reply.outcome == RegistryLiveOutcome::Reverted && at<int64_t>(SPAWN0) == 650'000'000ll && at<int64_t>(SPAWN1) == 650'000'000ll &&
              at<int64_t>(SPAWN2) == 900'000'000ll, "both names revert");
    }
}
bool waiting_reported(const registry::FieldRef& ref, const std::string& needle) {
    return std::any_of(g_last_report.lines.begin(), g_last_report.lines.end(),
                       [&](const registry::Line& line) { return line.field == ref && line.text.find(needle) != std::string::npos; });
}
// The probe of the review: a sets timing.release 0.5, b's releases[*].time claims every release. In either order a's change stays
// applied and writes nothing while b claims all; its read is null with the reason naming b; b reverted, a's 0.5 is back at once.
void ability_fully_claimed_moment_waits_and_returns() {
    const registry::FieldRef release{"abilities", "game:fire_cast", "timing.release"};
    for (const bool moment_first : {true, false}) {
        gd_fresh();
        RegistryLiveReply reply;
        uint64_t moment = 0, list = 0;
        for (const bool is_moment : {moment_first, !moment_first}) {
            const auto h = begin_change(is_moment ? 71 : 72, is_moment ? "a" : "b", ability_edit(is_moment ? "timing.release" : "releases[*].time", is_moment ? "0.5" : "0.4"));
            registry_live_commit(is_moment ? 71 : 72, h, &reply);
            check(reply.outcome == RegistryLiveOutcome::Applied, std::string(is_moment ? "the moment" : "the list edit") + " is accepted: " + reply.reason);
            (is_moment ? moment : list) = h;
        }
        const std::string order = moment_first ? " (moment first)" : " (list edit first)";
        check(at<int64_t>(SPAWN0) == 400'000'000ll && at<int64_t>(SPAWN1) == 400'000'000ll && at<int64_t>(SPAWN2) == 400'000'000ll,
              "b sets every release, a's moment writes none" + order);
        check(read("abilities", "game:fire_cast", "timing.release") == "null", "the fully claimed moment reads null" + order + ": " + read("abilities", "game:fire_cast", "timing.release"));
        std::string value, why;
        check(registry_live_read("abilities", "game:fire_cast", "timing.release", &value, {}, 0, &why) == KILN_OK && value == "null" &&
              why == "every event of this moment is set by a list edit (b)", "the read gives the reason" + order + ": " + why);
        registry_live_publish();
        check(waiting_reported(release, "every event of this moment is set by a list edit (b)"), "the report gives the reason, naming b" + order);
        registry_live_revert(72, list, &reply);
        check(reply.outcome == RegistryLiveOutcome::Reverted && at<int64_t>(SPAWN0) == 500'000'000ll && at<int64_t>(SPAWN1) == 500'000'000ll &&
              at<int64_t>(SPAWN2) == 900'000'000ll, "b's claim ends: a's moment applies again in this world" + order + ": " + std::to_string(at<int64_t>(SPAWN0)));
        check(read("abilities", "game:fire_cast", "timing.release") == "0.5", "and reads 0.5" + order);
        registry_live_revert(71, moment, &reply);
        check(reply.outcome == RegistryLiveOutcome::Reverted && at<int64_t>(SPAWN0) == 650'000'000ll && at<int64_t>(SPAWN1) == 650'000'000ll, "the moment reverts" + order);
    }
}
void ability_event_time_claims_follow_live_changes() {
    for (bool moment_first : {false, true}) {
        gd_fresh();
        RegistryLiveReply reply;
        uint64_t moment = 0, event = 0;
        for (bool is_moment : {moment_first, !moment_first}) {
            const auto h = begin_change(is_moment ? 71 : 72, is_moment ? "a" : "b", ability_edit(is_moment ? "timing.release" : "releases[0].time", is_moment ? "0.5" : "0.8"));
            registry_live_commit(is_moment ? 71 : 72, h, &reply);
            check(reply.outcome == RegistryLiveOutcome::Applied, "each live change is accepted: " + reply.reason);
            (is_moment ? moment : event) = h;
        }
        check(at<int64_t>(SPAWN0) == 800'000'000ll && at<int64_t>(SPAWN1) == 500'000'000ll, "the rule does not depend on the mods' order");
        registry_live_revert(72, event, &reply);
        check(at<int64_t>(SPAWN0) == 500'000'000ll && at<int64_t>(SPAWN1) == 500'000'000ll, "an event rejoins the moment when its own edit is removed");
        registry_live_revert(71, moment, &reply);
        check(at<int64_t>(SPAWN0) == 650'000'000ll && at<int64_t>(SPAWN1) == 650'000'000ll, "the remaining mod reverts");
    }
    gd_fresh();
    RegistryLiveReply reply;
    const auto h = begin_change(71, "a", "[{" + cast + R"("field":"timing.cost","op":0.5},{)" + cast + R"("field":"costs[0].ignore","op":["fuel"]}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(PAY0) == 500'000'000ll && at<uint8_t>(COST_MASK0) == 0x84,
          "a non-time leaf does not claim the moment and untouched list leaves pass through: " + reply.reason);
    registry_live_revert(71, h, &reply);
}
// review-abil: list rows the list binder refuses whole (a length change, an event's absent config they set) write no event time,
// so they take no event out of a timing moment: another mod's moment stays whole and applied when such a change is refused.
void ability_refused_list_edit_claims_no_moment() {
    for (uint32_t point : {4u, 2u})
        for (const std::string& bad : {std::string(R"("field":"releases","list":"clear")"), std::string(R"("field":"releases","list":{"append":[{"time":1}]})")}) {
            gd_fresh();
            RegistryLiveReply reply;
            const auto moment = begin_change(71, "a", ability_edit("timing.release", "0.5"), point);
            registry_live_commit(71, moment, &reply);
            check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(SPAWN0) == 500'000'000ll && at<int64_t>(SPAWN1) == 500'000'000ll,
                  "the moment is written: " + reply.reason);
            const auto list = begin_change(72, "b", "[{" + cast + bad + "}]", point);
            registry_live_commit(72, list, &reply);
            check(reply.outcome == RegistryLiveOutcome::Refused && reply.reason.find("keeps its releases") != std::string::npos,
                  "a length change is refused: " + reply.reason);
            check(at<int64_t>(SPAWN0) == 500'000'000ll && at<int64_t>(SPAWN1) == 500'000'000ll && read("abilities", "game:fire_cast", "timing.release") == "0.5",
                  "another mod's refused list edit leaves the moment whole and applied (point " + std::to_string(point) + "): " + std::to_string(at<int64_t>(SPAWN0)));
            registry_live_revert(71, moment, &reply);
            check(reply.outcome == RegistryLiveOutcome::Reverted && at<int64_t>(SPAWN0) == 650'000'000ll && at<int64_t>(SPAWN1) == 650'000'000ll, "the moment reverts");
        }
    // every buff event's time with one event's absent config: the list binder refuses those rows, so they take no buff moment
    gd_fresh();
    RegistryLiveReply reply;
    const auto moment = begin_change(71, "a", ability_edit("timing.buff", "0.5"));
    registry_live_commit(71, moment, &reply);
    check(reply.outcome == RegistryLiveOutcome::Applied && at<int64_t>(BUFF_EVENT0) == 500'000'000ll, "the buff moment is written: " + reply.reason);
    const auto list = begin_change(72, "b", "[{" + cast + R"("field":"buffs[*].time","op":0.3},{)" + cast + R"("field":"buffs[1].duration","op":2}])");
    registry_live_commit(72, list, &reply);
    check(reply.outcome == RegistryLiveOutcome::Refused && reply.reason.find("has no value of this field") != std::string::npos, "the absent config is refused: " + reply.reason);
    check(at<int64_t>(BUFF_EVENT0) == 500'000'000ll && at<int64_t>(BUFF_EVENT1) == 600'000'000ll && read("abilities", "game:fire_cast", "timing.buff") == "0.5",
          "the refused list edit leaves the buff moment applied: " + std::to_string(at<int64_t>(BUFF_EVENT0)));
    registry_live_revert(71, moment, &reply);
    check(at<int64_t>(BUFF_EVENT0) == 400'000'000ll, "the buff moment reverts");
}

// (R2b's "without the hooks": on the one writer kiln.gamedata is always linked; what it can lack is this world's entries)
void without_gamedata_entries_refused() {
    g_hooks = false;
    gd_fresh();
    g_hooks = true;
    RegistryLiveReply reply;
    const auto h = begin_change(71, "a", "[{" + buff + R"("field":"duration","op":5}])");
    registry_live_commit(71, h, &reply);
    check(reply.outcome == RegistryLiveOutcome::Refused && reply.reason.find("buffs[game:buff_cdbe9c80].duration: the entry is not in this world") != std::string::npos &&
              at<int64_t>(BUFF_AT + 8) == 10'000'000'000ll,
          "without kiln.gamedata's buff in this world the registry refuses, named: " + reply.reason);
}
}  // namespace

int main() {
    std::vector<std::string> errs;
    g_regmap = std::make_shared<registry::map::RegMap>();
    if (!registry::map::load_dir(KILN_REGMAP_DIR, "server", "f0d824be7fcd48ebfe2458ff5c28da26060c2074e3ec1fcac587e5a1d508aeb2", g_regmap.get(), &errs)) return 2;
    int failed = 0;
    const std::pair<const char*, void (*)()> tests[] = {
        {"ability_event_flags_write_read_revert", ability_event_flags_write_read_revert},
        {"ability_event_configs_absent_and_present", ability_event_configs_absent_and_present},
        {"ability_event_absent_config_edit_refused", ability_event_absent_config_edit_refused},
        {"ability_event_whole_element_leaves_absent_configs_out", ability_event_whole_element_leaves_absent_configs_out},
        {"ability_event_config_not_exact", ability_event_config_not_exact},
        {"ability_event_time_claim_excludes_only_that_event", ability_event_time_claim_excludes_only_that_event},
        {"ability_event_time_all_claimed_moment_waits", ability_event_time_all_claimed_moment_waits},
        {"ability_fully_claimed_moment_waits_and_returns", ability_fully_claimed_moment_waits_and_returns},
        {"ability_event_time_claims_follow_live_changes", ability_event_time_claims_follow_live_changes},
        {"ability_refused_list_edit_claims_no_moment", ability_refused_list_edit_claims_no_moment},
        {"ability_list_leaf_write_read_revert", ability_list_leaf_write_read_revert},
        {"ability_list_leaf_relative_add", ability_list_leaf_relative_add},
        {"ability_list_leaf_foreign_live_write", ability_list_leaf_foreign_live_write},
        {"ability_list_length_changes_refused", ability_list_length_changes_refused},
        {"buff_duration_read_write_revert", buff_duration_read_write_revert},
        {"buff_stacking_enum", buff_stacking_enum},
        {"buff_pack_below_and_foreign_writer", buff_pack_below_and_foreign_writer},
        {"ability_release_moves_the_moment", ability_release_moves_the_moment},
        {"ability_sound_effect_shake_and_noise_moments", ability_sound_effect_shake_and_noise_moments},
        {"ability_without_the_moment_refuses_that_entry", ability_without_the_moment_refuses_that_entry},
        {"ability_without_the_moment_reads_null", ability_without_the_moment_reads_null},
        {"data_section_binds_at_world_load", data_section_binds_at_world_load},
        {"gamedata_code_writers_in_kiln_words", gamedata_code_writers_in_kiln_words},
        {"without_gamedata_entries_refused", without_gamedata_entries_refused},
        {"buff_stacking_value_missing_names_the_kiln_field", buff_stacking_value_missing_names_the_kiln_field},
        {"ability_moment_is_written_whole", ability_moment_is_written_whole},
        {"a_reauthored_turn_tells_gamedata_after_its_flush", a_reauthored_turn_tells_gamedata_after_its_flush},
        {"buff_magnitude_read_write_revert", buff_magnitude_read_write_revert},
        {"buff_tick_interval_by_program", buff_tick_interval_by_program},
        {"ability_length_read_write_revert", ability_length_read_write_revert},
        {"ability_timing_and_length_take_any_game_duration", ability_timing_and_length_take_any_game_duration},
        {"buff_raw_map_key_read_write_revert", buff_raw_map_key_read_write_revert},
        {"buff_raw_map_key_is_its_named_field", buff_raw_map_key_is_its_named_field},
        {"buff_raw_map_key_after_a_pack_moved_the_named_field", buff_raw_map_key_after_a_pack_moved_the_named_field},
    };
    for (const auto& [name, fn] : tests) {
        try {
            fn();
        } catch (const std::exception& e) {
            ++failed;
            std::printf("registry-live-gamedata-test: FAIL %s: %s\n", name, e.what());
        }
    }
    std::printf("registry-live-gamedata-test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
