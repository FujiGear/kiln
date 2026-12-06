// SPDX-License-Identifier: MIT
// gate: binder worldState (directional door state through kiln.world's declared, tracked write slots)
#include "internal.h"
#include "kiln_game_enum.hpp"
#include "services/kiln_saves.h"
#include "services/kiln_spawn.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <thread>
#include <vector>

namespace kq {
namespace door {
struct Field {
    uint64_t at = 0;
    uint32_t bytes = 0;
};
Field toggle, changed, side, disabled, logic;
std::atomic<bool> on{false};
KilnHandle program = 0;
int st = -1, sd = -1, so = -1, sp = -1, sl = -1;
const KilnSavesApi *saves = nullptr;
const KilnSpawnApi *spawn = nullptr;
std::mutex mu;
struct Hold {
    std::string key;
    KilnVec3 pos{};
    KilnEntity entity = 0;
    int held = -1;
    uint8_t side = 0;
};
struct Order {
    KilnOwner owner;
    KilnEntity entity;
    int open = -1, lock = -1;
    uint8_t side = 0;
    KilnVec3 pos{};
};
std::map<KilnOwner, std::string> owners;
std::set<KilnOwner> retired;
std::vector<Hold> holds;
std::deque<Order> orders;
struct Applied {
    KilnVec3 pos;
    uint8_t disabled;
};
std::map<KilnEntity, Applied> applied;
std::string file;
uint32_t session = 0;
int64_t time_ns = 0;
bool loaded = false, dirty = false, disk_ok = true;

// The worker never reads game memory. Each job owns its world-qualified path and immutable bytes.
class Disk {
    struct Job {
        std::string path, text;
        bool load;
        uint32_t epoch;
    };
    struct Loaded {
        std::string path, text;
        uint32_t epoch;
        bool ok;
    };
    std::mutex mutex_;
    std::condition_variable cv_;
    std::deque<Job> jobs_;
    std::deque<Loaded> results_;
    std::thread worker_;
    bool stop_ = false, busy_ = false;
    void run() {
        for (;;) {
            Job j;
            {
                std::unique_lock l(mutex_);
                cv_.wait(l, [&] { return stop_ || !jobs_.empty(); });
                if (jobs_.empty() && stop_)
                    break;
                j = std::move(jobs_.front());
                jobs_.pop_front();
                busy_ = true;
            }
            std::string text;
            bool ok = true;
            try {
                auto path = std::filesystem::path(std::u8string(j.path.begin(), j.path.end()));
                if (j.load) {
                    if (!std::filesystem::exists(path)) {
                        auto backup = path;
                        backup += ".bak";
                        if (std::filesystem::exists(backup))
                            path = std::move(backup);
                    }
                    if (std::filesystem::exists(path)) {
                        std::ifstream in(path, std::ios::binary);
                        if (!in)
                            ok = false;
                        else {
                            text.assign(std::istreambuf_iterator<char>(in), {});
                            ok = !in.bad();
                        }
                    }
                } else {
                    std::filesystem::create_directories(path.parent_path());
                    auto tmp = path;
                    tmp += ".tmp";
                    {
                        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
                        out << j.text;
                        out.flush();
                        ok = bool(out);
                    }
                    if (ok) {
                        // Windows rename does not replace a destination. Keep a backup until the new snapshot is
                        // installed.
                        auto backup = path;
                        backup += ".bak";
                        std::error_code ec;
                        std::filesystem::remove(backup, ec);
                        if (std::filesystem::exists(path))
                            std::filesystem::rename(path, backup);
                        try {
                            std::filesystem::rename(tmp, path);
                        } catch (...) {
                            if (std::filesystem::exists(backup))
                                std::filesystem::rename(backup, path);
                            throw;
                        }
                        std::filesystem::remove(backup, ec);
                    }
                }
            } catch (...) {
                ok = false;
            }
            {
                std::lock_guard l(mutex_);
                if (j.load || !ok)
                    results_.push_back({j.path, std::move(text), j.epoch, ok});
                busy_ = false;
                cv_.notify_all();
            }
        }
    }

  public:
    ~Disk() { stop(); }
    void enqueue(std::string path, std::string text, bool load, uint32_t epoch = session) {
        std::lock_guard l(mutex_);
        if (!worker_.joinable())
            worker_ = std::thread([this] { run(); });
        jobs_.push_back({std::move(path), std::move(text), load, epoch});
        cv_.notify_all();
    }
    auto results() {
        std::lock_guard l(mutex_);
        auto r = std::move(results_);
        results_.clear();
        return r;
    }
    void idle() {
        std::unique_lock l(mutex_);
        cv_.wait(l, [&] { return jobs_.empty() && !busy_; });
    }
    void stop() {
        {
            std::lock_guard l(mutex_);
            stop_ = true;
            cv_.notify_all();
        }
        if (worker_.joinable())
            worker_.join();
    }
} disk;

bool valid_key(KilnStr key) {
    if (!key.ptr || !key.len)
        return false;
    for (size_t i = 0; i < key.len;) {
        const auto c = uint8_t(key.ptr[i++]);
        if (c < 32 || c == 127)
            return false;
        if (c < 128)
            continue;
        const unsigned count = c >= 0xc2 && c <= 0xdf ? 1 : c >= 0xe0 && c <= 0xef ? 2 : c >= 0xf0 && c <= 0xf4 ? 3 : 0;
        if (!count || count > key.len - i)
            return false;
        uint32_t cp = c & ((1u << (6 - count)) - 1u);
        for (unsigned n = 0; n < count; ++n) {
            const auto b = uint8_t(key.ptr[i++]);
            if ((b & 0xc0) != 0x80)
                return false;
            cp = (cp << 6) | (b & 63);
        }
        const uint32_t min = count == 1 ? 0x80 : count == 2 ? 0x800 : 0x10000;
        if (cp < min || cp > 0x10ffff || (cp >= 0xd800 && cp <= 0xdfff))
            return false;
    }
    return true;
}
bool near(const KilnVec3 &a, const KilnVec3 &b) {
    const double x = a.x - b.x, y = a.y - b.y, z = a.z - b.z;
    return x * x + y * y + z * z <= 0.25;
}
bool active(const std::string &key) {
    for (const auto &[owner, k] : owners)
        if (k == key && !retired.contains(owner))
            return true;
    return false;
}
std::string saved() {
    std::ostringstream out;
    out << "kiln-doors 1\n" << std::setprecision(17);
    for (const auto &h : holds)
        out << std::quoted(h.key) << ' ' << h.pos.x << ' ' << h.pos.y << ' ' << h.pos.z << '\n';
    return out.str();
}
void save() {
    if (loaded && dirty && !file.empty()) {
        disk.enqueue(file, saved(), false);
        dirty = false;
    }
}
void report(bool available, const char *why) {
    if (g_caps && g_caps->report)
        g_caps->report(
            g_owner, KilnStr{"queries.door_control", 20}, available ? KILN_CAP_AVAILABLE : KILN_CAP_UNAVAILABLE,
            available ? KILN_CAP_REASON_NONE : KILN_CAP_REASON_SERVICE_MISSING, KilnStr{why, std::strlen(why)});
}
void report_persistence(bool available, const char *why) {
    static std::string previous;
    static bool last = false;
    if (!g_caps || !g_caps->report || (last == available && previous == why))
        return;
    g_caps->report(g_owner, KilnStr{"queries.door_persistence", 24},
                   available ? KILN_CAP_AVAILABLE : KILN_CAP_UNAVAILABLE,
                   available ? KILN_CAP_REASON_NONE : KILN_CAP_REASON_SERVICE_MISSING, KilnStr{why, std::strlen(why)});
    previous = why;
    last = available;
}
bool field(const KilnTypesApi *types, const char *type, std::string_view name, const char *member_type,
           uint32_t width, Field &f) {
    const auto size = kiln::game_enum::type_size(types, type);
    if (!size || !types->type_field)
        return false;
    const auto *expected = types->type_by_name({member_type, std::strlen(member_type)});
    if (!expected)
        return false;
    // A struct's inner is its base at offset zero. Bound each base by its immediate derived type,
    // but keep the full component size for reads. Follow handles, not another lookup by name.
    std::set<const KilnType *> seen;
    auto limit = size;
    auto *ty = types->type_by_name({type, std::strlen(type)});
    while (ty && seen.insert(ty).second) {
        KilnTypeInfo info{};
        info.size = sizeof info;
        if (types->type_info(ty, &info) != KILN_OK || info.kind != KILN_TYPE_STRUCT || info.type_size > limit)
            return false;
        limit = info.type_size;
        for (uint32_t i = 0; i < info.field_count; ++i) {
            KilnTypeField m{};
            if (types->type_field(ty, i, &m) != KILN_OK || !m.name.ptr || !m.type)
                return false; // an unreadable own field might shadow the inherited one
            if (std::string_view(m.name.ptr, m.name.len) != name)
                continue;
            KilnTypeInfo member{};
            member.size = sizeof member;
            if (m.type != expected || types->type_info(m.type, &member) != KILN_OK || !member.type_size ||
                (width && member.type_size != width) || m.offset > limit || member.type_size > limit - m.offset)
                return false;
            f = {m.offset, size};
            return true;
        }
        ty = info.inner;
    }
    return false;
}
bool read(KilnEntity entity, const char *name, Field f, void *out, size_t bytes) {
    uint32_t n = 0;
    const auto hash = g_world->component_hash(KilnStr{name, std::strlen(name)});
    const auto *p = static_cast<const uint8_t *>(g_world->component(entity, hash, &n));
    if (!p || n != f.bytes)
        return false;
    std::memcpy(out, p + f.at, bytes);
    return true;
}
KilnResult state(KilnEntity entity, KilnQueryDoor &out) {
    uint8_t open = 0, s = 0;
    uint32_t writer = 0;
    if (!read(entity, "ServerToggleState", toggle, &open, 1) || !read(entity, "DirectionalInteraction", side, &s, 1))
        return KILN_ERR_NOT_FOUND;
    if (open > 1 || s > 2)
        return KILN_ERR_UNAVAILABLE;
    if (g_world->position(entity, &out.position) != KILN_OK)
        return KILN_ERR_NOT_FOUND;
    out.entity = entity;
    out.side = s;
    out.state = open ? KILN_DOOR_OPEN : KILN_DOOR_CLOSED;
    if (read(entity, "LogicGraphNodeConnected", logic, &writer, 4) && writer)
        out.state |= KILN_DOOR_LOGIC;
    {
        std::lock_guard l(mu);
        for (const auto &h : holds)
            if (h.entity == entity && near(h.pos, out.position) && active(h.key)) {
                out.state |= KILN_DOOR_LOCKED;
                break;
            }
    }
    std::snprintf(out.display_name, sizeof out.display_name, "Door %08x", entity);
    if (spawn && spawn->entity_info && spawn->template_get) {
        KilnEntitySnapshot e{};
        e.size = sizeof e;
        KilnTemplateInfo t{};
        t.size = sizeof t;
        if (spawn->entity_info(entity, &e) == KILN_OK && e.has_template &&
            spawn->template_get(&e.template_guid, &t) == KILN_OK && t.display[0])
            std::snprintf(out.display_name, sizeof out.display_name, "%.*s", int(sizeof t.display), t.display);
    }
    return KILN_OK;
}
KilnResult thread() { return !g_api->on_tick_thread() || in_program() ? KILN_ERR_WRONG_THREAD : KILN_OK; }
void KILN_CALL noop(void *) {}
KilnResult owner_ok(KilnOwner owner) {
    if (!owner)
        return KILN_ERR_INVALID_ARGUMENT;
    if (retired.contains(owner) || g_api->post(owner, &noop, nullptr) == KILN_ERR_REVOKED)
        return KILN_ERR_REVOKED;
    return KILN_OK;
}
void KILN_CALL each(KilnProgramCtx *ctx, uint64_t *iter, KilnEntity entity, void *) {
    if (!on)
        return;
    auto *t = reinterpret_cast<uint8_t *>(iter[st]);
    auto *d = reinterpret_cast<uint8_t *>(iter[sd]);
    auto *o = reinterpret_cast<uint8_t *>(iter[so]);
    const auto *p = reinterpret_cast<const uint8_t *>(iter[sp]);
    const auto *l = reinterpret_cast<const uint8_t *>(iter[sl]);
    if (!t || !d || !p)
        return;
    int64_t raw[3];
    std::memcpy(raw, p, 24);
    KilnVec3 pos{raw[0] / 4294967296., raw[1] / 4294967296., raw[2] / 4294967296.};
    uint32_t writer = 0;
    if (l)
        std::memcpy(&writer, l + logic.at, 4);
    std::lock_guard lock(mu);
    if (!session || !loaded)
        return;
    auto set = [&](int open, uint8_t swing) {
        g_world->mark_written(ctx, &iter[st]);
        g_world->mark_written(ctx, &iter[sd]);
        t[toggle.at] = uint8_t(open);
        std::memcpy(t + changed.at, &time_ns, 8);
        d[side.at] = open ? (swing ? swing : 2) : 0;
    };
    // Position identifies a streamed-out lock only. Never merge two live neighbours,
    // or consume multiple saved locks of the same namespace on the first door back.
    std::map<std::string_view, Hold *> candidates;
    if (!writer && o) for (auto &h : holds) {
        if (h.entity || !active(h.key) || !near(h.pos, pos)) continue;
        auto &best = candidates[h.key];
        auto distance = [&](const Hold &v) {
            return std::hypot(v.pos.x - pos.x, v.pos.y - pos.y, v.pos.z - pos.z);
        };
        if (!best || distance(h) < distance(*best)) best = &h;
    }
    for (auto &[key, h] : candidates) {
        if (std::any_of(holds.begin(), holds.end(), [&](const Hold &v) { return v.key == key && v.entity == entity; })) continue;
        h->entity = entity;
        h->held = t[toggle.at];
        h->side = d[side.at];
    }
    for (auto it = orders.begin(); it != orders.end();) {
        if (it->entity != entity) {
            ++it;
            continue;
        }
        auto order = *it;
        it = orders.erase(it);
        if (!near(order.pos, pos) || retired.contains(order.owner))
            continue;
        if (order.open >= 0) {
            if (writer)
                continue;
            set(order.open, order.side);
            for (auto &h : holds)
                if (h.entity == entity) {
                    h.held = order.open;
                    h.side = d[side.at];
                }
        } else if (order.lock >= 0) {
            const auto key = owners.find(order.owner);
            if (key == owners.end())
                continue;
            if (order.lock) {
                if (writer || !o)
                    continue;
                auto found = std::find_if(holds.begin(), holds.end(),
                                          [&](const Hold &h) { return h.key == key->second && h.entity == entity; });
                if (found == holds.end()) {
                    holds.push_back({key->second, pos, entity, int(t[toggle.at]), d[side.at]});
                    dirty = true;
                }
            } else {
                const auto n = holds.size();
                std::erase_if(holds, [&](const Hold &h) { return h.key == key->second && h.entity == entity; });
                dirty |= n != holds.size();
            }
        }
    }
    const Hold *held = nullptr;
    for (const auto &h : holds)
        if (h.entity == entity && active(h.key) && near(h.pos, pos)) {
            held = &h;
            break;
        }
    if (held && o) {
        auto it = applied.find(entity);
        if (it != applied.end() && !near(it->second.pos, pos))
            applied.erase(it);
        if (!applied.contains(entity))
            applied.emplace(entity, Applied{pos, o[disabled.at]});
        if (o[disabled.at] != 1) {
            g_world->mark_written(ctx, &iter[so]);
            o[disabled.at] = 1;
        }
        if (held->held >= 0 && t[toggle.at] != held->held)
            set(held->held, held->side);
    } else if (auto it = applied.find(entity); it != applied.end()) {
        if (o && near(it->second.pos, pos) && o[disabled.at] == 1) {
            g_world->mark_written(ctx, &iter[so]);
            o[disabled.at] = it->second.disabled;
        }
        applied.erase(it);
    }
}
void KILN_CALL tick(const KilnTickInfo *t, void *) {
    if (!on)
        return;
    if (g_world->program_info) {
        KilnWorldProgramInfo info{};
        info.size = sizeof info;
        if (g_world->program_info(program, &info) == KILN_OK &&
            (info.state == KILN_PROGRAM_REFUSED || info.state == KILN_PROGRAM_FAULTED)) {
            on = false;
            report(false, "the door program was refused or faulted in this world");
            return;
        }
    }
    const auto c = now();
    std::lock_guard l(mu);
    if (!world_ready(c))
        return;
    if (c.session != session) {
        save();
        session = c.session;
        disk_ok = true;
        holds.clear();
        orders.clear();
        applied.clear();
        loaded = false;
        file.clear();
    }
    if (file.empty()) {
        KilnSavesStatus status{};
        status.size = sizeof status;
        char dir[4096];
        size_t n = 0;
        if (!saves || !saves->status || saves->status(&status) != KILN_OK || !status.has_guid ||
            g_api->path(KILN_PATH_CONFIG, dir, sizeof dir, &n) != KILN_OK || n >= sizeof dir) {
            report_persistence(false, "waiting for qualified saves world GUID and config path");
            return;
        }
        std::string guid;
        for (auto b : status.world_guid) {
            char h[3];
            std::snprintf(h, sizeof h, "%02x", b);
            guid += h;
        }
        file = std::string(dir, n) + "/kiln.doors/" + guid + ".txt";
        disk.enqueue(file, {}, true);
    }
    for (auto &[path, text, epoch, ok] : disk.results()) {
        if (path != file || epoch != session) continue;
        if (!ok) {
            disk_ok = false;
            logf(KILN_LOG_ERROR, "queries: persisted door I/O failed; new locks are unavailable in this world");
        } else if (!loaded && disk_ok) {
            std::istringstream in(text);
            std::string line;
            std::getline(in, line);
            if (!line.empty() && line != "kiln-doors 1") {
                disk_ok = false;
                continue;
            }
            std::vector<Hold> parsed;
            while (std::getline(in, line)) {
                std::istringstream row(line);
                Hold h;
                if (!(row >> std::quoted(h.key) >> h.pos.x >> h.pos.y >> h.pos.z) || h.key.empty() ||
                    !std::isfinite(h.pos.x) || !std::isfinite(h.pos.y) || !std::isfinite(h.pos.z)) {
                    disk_ok = false;
                    break;
                }
                parsed.push_back(std::move(h));
            }
            if (disk_ok) {
                holds = std::move(parsed);
                loaded = true;
            }
        }
    }
    if (t && t->clock_period > 0 && t->clock <= uint64_t(INT64_MAX) / uint64_t(t->clock_period))
        time_ns = int64_t(t->clock) * t->clock_period;
    // A streamed-out door may return under another entity id. The persisted identity is its place, not that id.
    for (auto &h : holds)
        if (h.entity) {
            KilnVec3 current{};
            if (g_world->position(h.entity, &current) != KILN_OK || !near(h.pos, current)) {
                applied.erase(h.entity);
                h.entity = 0;
                h.held = -1;
            }
        }
    std::erase_if(orders, [&](const Order &o) {
        KilnVec3 current{};
        return g_world->position(o.entity, &current) != KILN_OK || !near(o.pos, current);
    });
    for (auto &[owner, key] : owners)
        if (g_api->post(owner, &noop, nullptr) == KILN_ERR_REVOKED)
            retired.insert(owner);
    save();
    report_persistence(loaded && disk_ok, disk_ok
                                              ? (loaded ? "world-qualified door sidecar loaded; background writes ready"
                                                        : "waiting for the door sidecar")
                                              : "door sidecar is unreadable or its I/O failed");
}
} // namespace door
void doors_ready() {
    using namespace door;
    if (kiln_caps_held(g_caps, KilnStr{"queries.door_control", 20}))
        return;
    const auto *types = kiln::game_enum::types(g_api);
    const bool layout = field(types, "keen::ecs::ServerToggleState", "state", "keen::bool", 1, toggle) &&
                        field(types, "keen::ecs::ServerToggleState", "lastChange", "keen::Time", 8, changed) &&
                        field(types, "keen::ecs::DirectionalInteraction", "state", "keen::ecs::DirectionalState", 1, side) &&
                        field(types, "keen::ecs::InteractionOfferRuntime", "isDisabled", "keen::bool", 1, disabled) &&
                        field(types, "keen::ecs::LogicGraphNodeConnected", "writerGraphId", "keen::LogicGraphId", 4, logic);
    Field transform_field, position;
    const bool transform = field(types, "keen::ecs::CurrentTransform", "transform", "keen::WorldTransform", 0, transform_field) &&
                           field(types, "keen::WorldTransform", "position", "keen::WorldPosition", 24, position) &&
                           transform_field.at == 0 && position.at == 0;
    if (!layout || !transform || !g_world || !g_world->mark_written || !g_world->register_program ||
        !g_world->program_slot || !g_world->component || !g_world->position) {
        report(false, "missing reflected door fields or tracked world programs");
        return;
    }
    saves = static_cast<const KilnSavesApi *>(
        g_api->service(KilnStr{KILN_SAVES_SERVICE, sizeof(KILN_SAVES_SERVICE) - 1}, 1));
    spawn = static_cast<const KilnSpawnApi *>(
        g_api->service(KilnStr{KILN_SPAWN_SERVICE, sizeof(KILN_SPAWN_SERVICE) - 1}, 1));
    static const KilnStr write[] = {{"ServerToggleState", 17}, {"DirectionalInteraction", 22}};
    static const KilnStr optional[] = {{"InteractionOfferRuntime", 23}};
    static const KilnStr read[] = {{"CurrentTransform", 16}};
    static const KilnStr read_opt[] = {{"LogicGraphNodeConnected", 23}};
    KilnProgramDesc d{};
    d.size = sizeof d;
    d.flags = KILN_PROGRAM_HOST_ONLY | KILN_PROGRAM_BARRIER;
    d.name = {"kiln_queries_doors", 18};
    d.each = &each;
    d.write = {write, 2, 0};
    d.write_optional = {optional, 1, 0};
    d.read = {read, 1, 0};
    d.read_optional = {read_opt, 1, 0};
    if (g_world->register_program(g_owner, &d, &program) != KILN_OK) {
        report(false, "door program registration refused");
        return;
    }
    st = g_world->program_slot(program, KILN_SLOT_WRITE, write[0]);
    sd = g_world->program_slot(program, KILN_SLOT_WRITE, write[1]);
    so = g_world->program_slot(program, KILN_SLOT_WRITE, optional[0]);
    sp = g_world->program_slot(program, KILN_SLOT_READ, read[0]);
    sl = g_world->program_slot(program, KILN_SLOT_READ, read_opt[0]);
    KilnHandle sub = 0;
    if (std::min({st, sd, so, sp, sl}) < 0 ||
        g_api->subscribe_tick(g_owner, KILN_TICK_PRE, &tick, nullptr, &sub) != KILN_OK) {
        report(false, "door program slots or ticks missing");
        return;
    }
    report_persistence(false, "waiting for the first world-qualified door sidecar");
    on = true;
    report(true,
           "directional doors through reflected tracked program writes; locks restore by namespace/world GUID/place");
}
void doors_closed() {
    using namespace door;
    std::lock_guard l(mu);
    save();
    session = 0;
    loaded = false;
    file.clear();
    holds.clear();
    orders.clear();
    applied.clear();
}
void doors_shutdown() {
    doors_closed();
    door::disk.stop();
}
KilnResult KILN_CALL t_door_bind(KilnOwner owner, KilnStr key) {
    using namespace door;
    if (!valid_key(key))
        return KILN_ERR_INVALID_ARGUMENT;
    std::lock_guard l(mu);
    if (auto rc = owner_ok(owner); rc != KILN_OK)
        return rc;
    std::string text(key.ptr, key.len);
    for (const auto &[o, k] : owners)
        if (o != owner && !retired.contains(o) && k == text)
            return KILN_ERR_INVALID_ARGUMENT;
    if (auto it = owners.find(owner); it != owners.end() && it->second != text)
        return KILN_ERR_INVALID_ARGUMENT;
    owners[owner] = std::move(text);
    return KILN_OK;
}
KilnResult KILN_CALL t_door_state(KilnEntity entity, KilnQueryDoor *out) {
    using namespace door;
    if (!out || out->size < sizeof *out || !entity)
        return KILN_ERR_INVALID_ARGUMENT;
    if (auto rc = thread(); rc != KILN_OK)
        return rc;
    if (!on || !world_ready(now()))
        return KILN_ERR_UNAVAILABLE;
    KilnQueryDoor answer{};
    answer.size = out->size;
    const auto rc = state(entity, answer);
    if (rc == KILN_OK)
        *out = answer;
    return rc;
}
KilnResult KILN_CALL t_door_set(KilnOwner owner, KilnEntity entity, uint32_t open, uint32_t swing) {
    using namespace door;
    if (open > 1 || swing > 2)
        return KILN_ERR_INVALID_ARGUMENT;
    KilnQueryDoor s{};
    s.size = sizeof s;
    if (auto rc = t_door_state(entity, &s); rc != KILN_OK)
        return rc;
    std::lock_guard l(mu);
    if (auto rc = owner_ok(owner); rc != KILN_OK)
        return rc;
    if (!loaded)
        return KILN_ERR_UNAVAILABLE;
    if (s.state & KILN_DOOR_LOGIC)
        return KILN_ERR_INVALID_ARGUMENT;
    bool effective = (s.state & KILN_DOOR_OPEN) != 0;
    for (const auto &o : orders)
        if (o.entity == entity && o.open >= 0)
            effective = o.open != 0;
    if (effective == (open != 0))
        return KILN_ERR_INVALID_ARGUMENT;
    orders.push_back({owner, entity, int(open), -1, uint8_t(swing), s.position});
    return KILN_OK;
}
KilnResult KILN_CALL t_door_lock(KilnOwner owner, KilnEntity entity, uint32_t locked) {
    using namespace door;
    if (locked > 1)
        return KILN_ERR_INVALID_ARGUMENT;
    KilnQueryDoor s{};
    s.size = sizeof s;
    if (auto rc = t_door_state(entity, &s); rc != KILN_OK)
        return rc;
    std::lock_guard l(mu);
    if (auto rc = owner_ok(owner); rc != KILN_OK)
        return rc;
    if (!loaded || !disk_ok || kiln_caps_held(g_caps, KilnStr{"queries.door_persistence", 24}))
        return KILN_ERR_UNAVAILABLE;
    if (!owners.contains(owner))
        return KILN_ERR_INVALID_ARGUMENT;
    uint8_t old = 0;
    if (locked && ((s.state & KILN_DOOR_LOGIC) || !read(entity, "InteractionOfferRuntime", disabled, &old, 1)))
        return KILN_ERR_INVALID_ARGUMENT;
    orders.push_back({owner, entity, -1, int(locked), 0, s.position});
    return KILN_OK;
}
KilnResult KILN_CALL t_door_release_owner(KilnOwner owner) {
    using namespace door;
    if (!owner)
        return KILN_ERR_INVALID_ARGUMENT;
    std::lock_guard l(mu);
    retired.insert(owner);
    std::erase_if(orders, [&](const Order &o) { return o.owner == owner; });
    return KILN_OK;
}
} // namespace kq
