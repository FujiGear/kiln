// SPDX-License-Identifier: MIT
// Production directional-door service, tracked slots and real sidecar I/O; fake world leaves, ASan/UBSan.
#include "../doors.cpp"
#include "../../../plugins/emf/tests/fake_game_types.h"
#include <chrono>
#include <cstdlib>
#include "nlohmann/json.hpp"

// Load the real type graph, including own fields and base links (not flattened test-only components).
static std::map<std::string, std::string> bases;
static std::map<std::string, std::vector<std::string>> member_types;
static void real_types(fake_game_types::Catalog &catalog, const char *path) {
    nlohmann::json doc;
    std::ifstream(path) >> doc;
    for (const auto &t : doc["types"]) {
        const std::string name = t["qualifiedName"];
        std::vector<std::pair<std::string, uint64_t>> fields;
        for (const auto &f : t.value("fields", nlohmann::json::array())) {
            fields.emplace_back(f["name"], f["offset"]);
            member_types[name].push_back(f["type"]);
        }
        auto &type = catalog.add_struct(name, t["size"], std::move(fields));
        type.kind = t["kind"];
        if (t.contains("inner")) bases[name] = t["inner"];
    }
}
static KilnResult KILN_CALL real_type_info(const KilnType *type, KilnTypeInfo *out) {
    const auto rc = fake_game_types::type_info(type, out);
    if (rc == KILN_OK) {
        const auto it = bases.find(std::string(out->qualified_name.ptr, out->qualified_name.len));
        if (it != bases.end()) out->inner = fake_game_types::type_by_name({it->second.data(), it->second.size()});
    }
    return rc;
}
static KilnResult KILN_CALL real_type_field(const KilnType *type, uint32_t i, KilnTypeField *out) {
    const auto rc = fake_game_types::type_field(type, i, out);
    if (rc != KILN_OK) return rc;
    const auto &name = member_types.at(fake_game_types::of(type)->qname).at(i);
    out->type = fake_game_types::type_by_name(fake_game_types::ks(name));
    return out->type ? KILN_OK : KILN_ERR_NOT_FOUND;
}
namespace kq {
const KilnApi *g_api = nullptr;
KilnOwner g_owner = 99;
const KilnWorldApi *g_world = nullptr;
const KilnCapsApi *g_caps = nullptr;
GridLayout g_layout{};
std::atomic<bool> g_grid_ok{false};
void logf(int32_t, const char *, ...) {}
uint32_t fake_session = 1;
Clock now() { return {fake_session, 1, true}; }
bool world_ready(const Clock &c) { return c.world; }
bool frame_charge(KilnOwner, uint32_t) { return true; }
} // namespace kq
using namespace kq;
static int checks = 0;
#define CHECK(x)                                                                                                       \
    do {                                                                                                               \
        ++checks;                                                                                                      \
        if (!(x)) {                                                                                                    \
            std::printf("FAIL %d: %s\n", __LINE__, #x);                                                                \
            std::exit(1);                                                                                              \
        }                                                                                                              \
    } while (0)
static fake_game_types::Catalog catalog;
static KilnTypesApi types{};
static KilnSavesApi saves_api{};
static std::map<std::pair<KilnEntity, uint32_t>, std::vector<uint8_t>> memory;
static std::string config;
static uint8_t guid_byte = 1;
static bool tick_thread = true, inside = false, program_refused = false;
static int marks = 0;
static uint32_t hash(std::string_view s) {
    uint32_t h = 2166136261;
    for (auto c : s)
        h = (h ^ uint8_t(c)) * 16777619;
    return h;
}
static auto &bytes(KilnEntity e, const char *n) { return memory[{e, hash(std::string("keen::ecs::") + n)}]; }
static void populate(KilnEntity e) {
    bytes(e, "ServerToggleState") = std::vector<uint8_t>(24);
    bytes(e, "DirectionalInteraction") = std::vector<uint8_t>(160);
    bytes(e, "InteractionOfferRuntime") = std::vector<uint8_t>(56);
    bytes(e, "CurrentTransform") = std::vector<uint8_t>(56);
    bytes(e, "LogicGraphNodeConnected") = std::vector<uint8_t>(8);
    int64_t p[3] = {int64_t(10) << 32, int64_t(20) << 32, int64_t(30) << 32};
    std::memcpy(bytes(e, "CurrentTransform").data(), p, 24);
}
static void run(KilnEntity e) {
    uint64_t iter[20]{};
    iter[0] = reinterpret_cast<uintptr_t>(bytes(e, "ServerToggleState").data());
    iter[6] = reinterpret_cast<uintptr_t>(bytes(e, "DirectionalInteraction").data());
    iter[12] = reinterpret_cast<uintptr_t>(bytes(e, "InteractionOfferRuntime").data());
    iter[18] = reinterpret_cast<uintptr_t>(bytes(e, "CurrentTransform").data());
    iter[19] = reinterpret_cast<uintptr_t>(bytes(e, "LogicGraphNodeConnected").data());
    door::each(nullptr, iter, e, nullptr);
}
int main(int argc, char **argv) {
    CHECK(argc == 3);
    config = (std::filesystem::path(argv[1]) /
              ("door-fixture-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count())))
                 .string();
    KilnApi api{};
    KilnWorldApi world{};
    g_api = &api;
    g_world = &world;
    real_types(catalog, argv[2]);
    types = fake_game_types::api(&catalog);
    types.type_info = &real_type_info;
    types.type_field = &real_type_field;
    uint64_t at = 99;
    uint32_t width = 0;
    CHECK(!kiln::game_enum::field(&types, "keen::ecs::ServerToggleState", "state", &at, &width));
    CHECK(!kiln::game_enum::field(&types, "keen::ecs::CurrentTransform", "position", &at, &width));
    door::Field inherited;
    CHECK(door::field(&types, "keen::ecs::ServerToggleState", "state", "keen::bool", 1, inherited) &&
          inherited.at == 0 && inherited.bytes == 24);
    CHECK(!door::field(&types, "keen::ecs::ServerToggleState", "state", "keen::bool", 4, inherited));
    api.on_tick_thread = []() { return tick_thread; };
    api.post = [](KilnOwner, KilnTaskFn, void *) -> KilnResult { return KILN_OK; };
    api.service = [](KilnStr n, uint32_t) -> const void * {
        const std::string s(n.ptr, n.len);
        return s == KILN_TYPES_SERVICE   ? static_cast<void *>(&types)
               : s == KILN_SAVES_SERVICE ? static_cast<void *>(&saves_api)
                                         : nullptr;
    };
    api.subscribe_tick = [](KilnOwner, int32_t, KilnTickFn, void *, KilnHandle *out) -> KilnResult {
        *out = 1;
        return KILN_OK;
    };
    api.path = [](int32_t, char *out, size_t cap, size_t *n) -> KilnResult {
        *n = config.size();
        if (cap <= *n)
            return KILN_ERR_BUFFER_TOO_SMALL;
        std::memcpy(out, config.data(), *n);
        return KILN_OK;
    };
    saves_api.status = [](KilnSavesStatus *out) -> KilnResult {
        out->has_guid = 1;
        std::memset(out->world_guid, guid_byte, 16);
        return KILN_OK;
    };
    world.header.size = sizeof world;
    world.in_program = []() { return inside ? 1u : 0u; };
    world.component_hash = [](KilnStr n) { return hash("keen::ecs::" + std::string(n.ptr, n.len)); };
    world.component = [](KilnEntity e, uint32_t h, uint32_t *n) -> const void * {
        auto it = memory.find({e, h});
        if (it == memory.end())
            return nullptr;
        *n = it->second.size();
        return it->second.data();
    };
    world.position = [](KilnEntity e, KilnVec3 *out) -> KilnResult {
        auto &p = bytes(e, "CurrentTransform");
        if (p.size() < 24)
            return KILN_ERR_NOT_FOUND;
        int64_t raw[3];
        std::memcpy(raw, p.data(), 24);
        *out = {raw[0] / 4294967296., raw[1] / 4294967296., raw[2] / 4294967296.};
        return KILN_OK;
    };
    world.exists = [](KilnEntity e) { return memory.contains({e, hash("keen::ecs::ServerToggleState")}); };
    world.mark_written = [](KilnProgramCtx *, const uint64_t *) { ++marks; };
    world.register_program = [](KilnOwner, const KilnProgramDesc *d, KilnHandle *out) -> KilnResult {
        CHECK(d->write.count == 2 && d->write_optional.count == 1);
        CHECK(d->flags & KILN_PROGRAM_BARRIER);
        *out = 1;
        return KILN_OK;
    };
    world.program_info = [](KilnHandle, KilnWorldProgramInfo *out) -> KilnResult {
        out->state = program_refused ? KILN_PROGRAM_REFUSED : KILN_PROGRAM_ACTIVE;
        return KILN_OK;
    };
    world.program_slot = [](KilnHandle, int32_t, KilnStr n) -> int32_t {
        const std::string s(n.ptr, n.len);
        return s == "ServerToggleState"         ? 0
               : s == "DirectionalInteraction"  ? 6
               : s == "InteractionOfferRuntime" ? 12
               : s == "CurrentTransform"        ? 18
                                                : 19;
    };
    tick_thread = false;
    CHECK(t_door_bind(3, {"preworld", 8}) == KILN_OK);
    CHECK(t_door_release_owner(3) == KILN_OK);
    tick_thread = true;
    CHECK(t_door_bind(4, {"bad\nkey", 7}) == KILN_ERR_INVALID_ARGUMENT);
    populate(2000);
    KilnQueryDoor out{};
    out.size = sizeof out;
    CHECK(t_door_state(2000, &out) == KILN_ERR_UNAVAILABLE);
    // Same widths and offsets as the real layout, but the nested field path no longer exists.
    auto refused = [&] {
        doors_ready();
        return !door::program && t_door_state(2000, &out) == KILN_ERR_UNAVAILABLE;
    };
    auto &transform_type = member_types.at("keen::ecs::CurrentTransform").at(0);
    const auto transform_saved = std::exchange(transform_type, "keen::ecs::InteractionOfferRuntime");
    CHECK(refused());
    transform_type = transform_saved;
    auto &position_type = member_types.at("keen::WorldTransform").at(0);
    const auto position_saved = std::exchange(position_type, "keen::ecs::ServerToggleState");
    CHECK(refused());
    position_type = position_saved;

    // Don't fall through an unreadable derived declaration and write the base's state instead.
    auto &own = catalog.types.at("keen::ecs::ServerToggleState").fields.at(0).first;
    auto &own_type = member_types.at("keen::ecs::ServerToggleState").at(0);
    const auto own_saved = std::exchange(own, "state");
    const auto type_saved = std::exchange(own_type, "missing");
    CHECK(refused());
    own = own_saved;
    own_type = type_saved;

    auto &base = bases.at("keen::ecs::ServerToggleState");
    const auto base_saved = std::exchange(base, "keen::ecs::ServerToggleState");
    CHECK(refused()); // cycle with no state
    catalog.add_struct("ShortBase", 8, {});
    bases["ShortBase"] = base_saved;
    base = "ShortBase";
    CHECK(refused()); // the 16-byte ToggleState can't be a base of an 8-byte intermediate
    base = base_saved;
    doors_ready();
    CHECK(door::on);
    CHECK(t_door_bind(1, {"test", 4}) == KILN_OK);
    CHECK(t_door_bind(2, {"test", 4}) == KILN_ERR_INVALID_ARGUMENT);
    KilnTickInfo time{};
    time.clock = 10;
    time.clock_period = 100;
    door::tick(&time, nullptr);
    door::disk.idle();
    door::tick(&time, nullptr);
    CHECK(t_door_state(2000, &out) == KILN_OK && out.state == KILN_DOOR_CLOSED && out.display_name[0]);
    CHECK(t_door_set(1, 2000, 0, 0) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(t_door_set(1, 2000, 1, 1) == KILN_OK);
    CHECK(bytes(2000, "ServerToggleState")[0] == 0);
    CHECK(t_door_set(1, 2000, 1, 2) == KILN_ERR_INVALID_ARGUMENT); // queued effective state
    run(2000);
    CHECK(bytes(2000, "ServerToggleState")[0] == 1 && bytes(2000, "DirectionalInteraction")[0] == 1);
    int64_t stamp = 0;
    std::memcpy(&stamp, bytes(2000, "ServerToggleState").data() + 8, 8);
    CHECK(stamp == 1000 && marks == 2);
    CHECK(t_door_lock(1, 2000, 1) == KILN_OK);
    run(2000);
    CHECK(bytes(2000, "InteractionOfferRuntime")[46] == 1);
    // Nearby doors are distinct while live. Unlocking the neighbour cannot release this hold.
    populate(2002);
    int64_t next_x = (int64_t(10) << 32) + (int64_t(1) << 30);
    std::memcpy(bytes(2002, "CurrentTransform").data(), &next_x, sizeof next_x);
    CHECK(t_door_lock(1, 2002, 1) == KILN_OK);
    run(2002);
    CHECK(t_door_state(2002, &out) == KILN_OK && (out.state & KILN_DOOR_LOCKED));
    CHECK(t_door_lock(1, 2002, 0) == KILN_OK);
    run(2002);
    CHECK(t_door_state(2000, &out) == KILN_OK && (out.state & KILN_DOOR_LOCKED));
    std::erase_if(memory, [](const auto &entry) { return entry.first.first == 2000; });
    populate(2001);
    door::tick(&time, nullptr);
    run(2001);
    CHECK(t_door_state(2001, &out) == KILN_OK && (out.state & KILN_DOOR_LOCKED));
    std::erase_if(memory, [](const auto &entry) { return entry.first.first == 2001; });
    populate(2000);
    door::tick(&time, nullptr);
    run(2000);
    CHECK(t_door_set(1, 2000, 1, 1) == KILN_OK);
    run(2000);
    bytes(2000, "ServerToggleState")[0] = 0;
    run(2000);
    CHECK(bytes(2000, "ServerToggleState")[0] == 1);
    CHECK(t_door_set(1, 2000, 0, 0) == KILN_OK);
    run(2000);
    CHECK(bytes(2000, "DirectionalInteraction")[0] == 0);
    CHECK(t_door_state(2000, &out) == KILN_OK && (out.state & KILN_DOOR_LOCKED));
    uint32_t writer = 4;
    std::memcpy(bytes(2000, "LogicGraphNodeConnected").data(), &writer, 4);
    CHECK(t_door_set(1, 2000, 1, 2) == KILN_ERR_INVALID_ARGUMENT);
    CHECK(t_door_lock(1, 2000, 0) == KILN_OK);
    run(2000);
    CHECK(bytes(2000, "InteractionOfferRuntime")[46] == 0);
    writer = 0;
    std::memcpy(bytes(2000, "LogicGraphNodeConnected").data(), &writer, 4);
    CHECK(t_door_bind(2, {"other", 5}) == KILN_OK);
    CHECK(t_door_lock(1, 2000, 1) == KILN_OK);
    CHECK(t_door_lock(2, 2000, 1) == KILN_OK);
    run(2000);
    CHECK(t_door_lock(2, 2000, 0) == KILN_OK);
    run(2000);
    CHECK(bytes(2000, "InteractionOfferRuntime")[46] == 1);
    door::tick(&time, nullptr);
    door::disk.idle();
    doors_closed();
    memory.clear();
    populate(3000);
    door::tick(&time, nullptr);
    door::disk.idle();
    door::tick(&time, nullptr);
    run(3000);
    CHECK(t_door_state(3000, &out) == KILN_OK &&
          (out.state & KILN_DOOR_LOCKED)); // restored by place, not obsolete entity id
    // A completed read from an earlier visit to the same world must not become the next visit's snapshot.
    const auto oldfile = door::file;
    door::disk.enqueue(oldfile, {}, true);
    door::disk.idle();
    doors_closed();
    memory.clear();
    populate(3000);
    door::disk.enqueue(oldfile, "kiln-doors 1\n", false);
    door::disk.idle();
    ++fake_session;
    door::tick(&time, nullptr);
    door::disk.idle();
    door::tick(&time, nullptr);
    run(3000);
    CHECK(t_door_state(3000, &out) == KILN_OK && !(out.state & KILN_DOOR_LOCKED));
    CHECK(t_door_lock(1, 3000, 1) == KILN_OK);
    run(3000);
    CHECK(bytes(3000, "InteractionOfferRuntime")[46] == 1);
    CHECK(t_door_release_owner(1) == KILN_OK);
    run(3000);
    CHECK(bytes(3000, "InteractionOfferRuntime")[46] == 0);
    CHECK(t_door_bind(1, {"test", 4}) == KILN_ERR_REVOKED);
    tick_thread = false;
    CHECK(t_door_state(3000, &out) == KILN_ERR_WRONG_THREAD);
    tick_thread = true;
    inside = true;
    CHECK(t_door_set(2, 3000, 1, 0) == KILN_ERR_WRONG_THREAD);
    inside = false;
    CHECK(t_door_state(9999, &out) == KILN_ERR_NOT_FOUND);
    CHECK(t_door_set(2, 3000, 1, 3) == KILN_ERR_INVALID_ARGUMENT);
    // Recover the committed backup if a process stops between the two rename operations.
    const auto recovery = oldfile + ".recovery";
    {
        std::ofstream backup(recovery + ".bak");
        backup << "kiln-doors 1\n\"test\" 10 20 30\n";
    }
    door::disk.enqueue(recovery, {}, true);
    door::disk.idle();
    bool recovered = false;
    for (const auto &r : door::disk.results())
        if (r.path == recovery)
            recovered = r.text.find("test") != std::string::npos;
    CHECK(recovered);
    // A world whose sidecar cannot be read fails closed; an unrelated GUID must still load.
    doors_closed();
    door::disk.idle();
    ++fake_session;
    guid_byte = 0xab;
    const auto broken = std::filesystem::path(oldfile).parent_path() / "abababababababababababababababab.txt";
    std::filesystem::create_directory(broken);
    door::tick(&time, nullptr); door::disk.idle(); door::tick(&time, nullptr);
    CHECK(t_door_lock(2, 3000, 1) == KILN_ERR_UNAVAILABLE);
    doors_closed();
    ++fake_session;
    guid_byte = 0xcd;
    door::tick(&time, nullptr); door::disk.idle(); door::tick(&time, nullptr);
    CHECK(t_door_lock(2, 3000, 1) == KILN_OK);
    program_refused = true;
    door::tick(&time, nullptr);
    CHECK(t_door_state(3000, &out) == KILN_ERR_UNAVAILABLE);
    doors_shutdown();
    std::filesystem::remove_all(config);
    std::printf("native doors_test: %d checks, 0 failures\n", checks);
    return 0;
}
