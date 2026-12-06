// SPDX-License-Identifier: MIT
// EMF v37-v49 paths on kiln.queries: profiles, traversal/door results and used plans use the appended Ex slots.
// The native queue owns engine calls and identity; old tables explicitly refuse extended options.
#include <intrin.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>

#include "emf_internal.h"
#include "services/kiln_queries.h"
#include "v26_model.h"

namespace kemf {
namespace {
const KilnQueriesApi* queries() {
    if (!g_api || !g_api->service) return nullptr;
    const auto* q = static_cast<const KilnQueriesApi*>(g_api->service(kstr(KILN_QUERIES_SERVICE), 1));
    return q && q->header.size >= offsetof(KilnQueriesApi, path_retire) + sizeof(q->path_retire) &&
                   q->path_submit && q->path_cancel && q->path_poll && q->path_retire ? q : nullptr;
}
EmfWorld* server_world() { return g_api && g_api->world ? reinterpret_cast<EmfWorld*>(g_api->world(KILN_WORLD_SERVER)) : nullptr; }
struct Request {
    uint32_t id = 0;
    EmfPathQuery query{};
    Mod* mod = nullptr;
    KilnOwner owner = 0;
    uint64_t token = 0;
    KilnQueryPathPlan plan{};
    EmfPathCallback cb = nullptr;
    void* user = nullptr;
    bool cancelled = false;
};
struct Done {
    Request request;
    EmfPathResult result{};
    std::vector<EmfPathPoint> points;
    std::vector<uint32_t> doors;
};
std::mutex mutex;
std::map<uint32_t, Request> pending;
std::set<KilnOwner> owners;  // one consumer per EMF mod; never shares managed PathPump's private owners
uint32_t next_id = 1;
bool stopping = false;
bool running(const Mod* m) {
    return !m || (m->status != EMF_MOD_DISABLED && m->status != EMF_MOD_REJECTED && m->status != EMF_MOD_FAILED);
}
std::string text(KilnStr s) { return s.ptr && s.len ? std::string(s.ptr, s.len) : std::string(); }

std::string check(const EmfPathQuery& q) {
    for (int i = 0; i < 3; ++i)
        if (!std::isfinite(q.from[i]) || !std::isfinite(q.to[i]) || std::abs(q.from[i]) > 100000 || std::abs(q.to[i]) > 100000)
            return "bad numbers (positions in metres, width and height 0-64 m)";
    if (!std::isfinite(q.width) || !std::isfinite(q.height) || q.width < 0 || q.height < 0 || q.width > 64 || q.height > 64)
        return "bad numbers (positions in metres, width and height 0-64 m)";
    constexpr uint16_t known = EMF_PATH_WALK | EMF_PATH_JUMP_UP | EMF_PATH_JUMP_DOWN | EMF_PATH_JUMP_ACROSS |
                               EMF_PATH_OPEN_DOOR | EMF_PATH_SWIM;
    if (q.moves & ~known) return "unknown move bits (EMF_PATH_*)";
    if (q.max_nodes > 20000) return "max_nodes over 20000";
    if (q.as_state != EMF_PATH_AS_CALM && q.as_state != EMF_PATH_AS_GUARD) return "unknown as_state (EMF_PATH_AS_*)";
    if (q.as_state && !q.as_entity) return "as_state needs as_entity (the creature whose state it plans in)";

    return {};
}
uint32_t default_anchor() {
    if (S.client && S.client->state) {
        KilnClientState state{};
        state.size = sizeof state;
        if (S.client->state(&state) == KILN_OK && state.local_player) return state.local_player;
    }
    if (S.players && S.players->list) {
        KilnPlayer p{};
        p.size = sizeof p;
        uint32_t count = 0;
        const auto rc = S.players->list(KILN_PLAYERS_LIST_IN_GAME, &p, 1, &count);
        if ((rc == KILN_OK || rc == KILN_ERR_BUFFER_TOO_SMALL) && count) return p.entity;
    }
    return 0;
}
bool supports_ex(const KilnQueriesApi* q) {
    return q->header.size >= offsetof(KilnQueriesApi, path_poll_ex) + sizeof(q->path_poll_ex) && q->path_submit_ex && q->path_poll_ex;
}
bool needs_ex(const EmfPathQuery& q) { return q.as_entity || q.as_state || (q.moves & ~EMF_PATH_WALK); }
constexpr char kNoEx[] = "extended path planning is not available in this kiln.queries";
// Tick thread only. A refusal at admission makes no callback for a synchronous caller.
std::string submit(Request& r, const KilnQueriesApi* q) {
    KilnQueryPathRequest in{};
    in.size = sizeof in;
    in.anchor = r.query.owner ? r.query.owner : default_anchor();
    if (!in.anchor) return "no owner entity (the game ties a query to one; pass owner, or have a player in the world)";
    in.from = {r.query.from[0], r.query.from[1], r.query.from[2]};
    in.to = {r.query.to[0], r.query.to[1], r.query.to[2]};
    // Quantize as EMF does before native admission: its normalizer's epsilon must not erase a tiny positive room.
    in.horizontal_space = std::ceil(r.query.width * 2.0f) * 0.5f;
    in.vertical_space = std::ceil(r.query.height * 2.0f) * 0.5f;
    in.max_iterations = r.query.max_nodes ? r.query.max_nodes : 2000;
    in.closest_fallback = r.query.closest != 0;
    KilnQueryPathAdmission out{};
    out.size = sizeof out;
    KilnResult rc;
    if (supports_ex(q)) {
        KilnQueryPathRequestEx ex{}; ex.size=sizeof ex; ex.path=in;
        ex.flags=KILN_PATH_EXCLUDE_CLOSED_DOORS | KILN_PATH_ANCHOR_EXISTENCE | KILN_PATH_CREATE_ONCE;
        ex.as_entity=r.query.as_entity; ex.as_state=r.query.as_state; ex.moves=r.query.moves;
        ex.jump_up=r.query.max_jump_up; ex.jump_down=r.query.max_jump_down; ex.timeout_ms=10000;
        KilnQueryPathAdmissionEx admitted{}; admitted.size=sizeof admitted;
        rc=q->path_submit_ex(r.owner,&ex,&admitted); out=admitted.admission; r.plan=admitted.plan;
    } else {
        if (needs_ex(r.query)) return kNoEx;
        rc=q->path_submit(r.owner,&in,&out);
    }
    if (rc != KILN_OK || !out.ok || !out.request) {
        std::string why = text(out.reason);
        if (why.empty()) {
            if (rc == KILN_ERR_INVALID_ARGUMENT)
                why = "native path parameters refused (numbers do not fit this runtime's query)";
            else if (rc == KILN_ERR_UNAVAILABLE) why = "path service is off on this game build or the world is not ready";
            else if (rc == KILN_ERR_WRONG_THREAD) why = "not between server steps (InsideProgram)";
            else if (rc == KILN_ERR_REVOKED) why = "query owner retired";
            else why = "native admission refused (status " + std::to_string(out.status) + ", result " + std::to_string(rc) + ")";
        }
        if (out.status == KQ_QUEUE_FULL) why += " (this native runtime refused admission)";
        if (out.status == KQ_IDENTITY_UNAVAILABLE) why += " (the anchor needs CurrentTransform and SpawnTime)";
        return "kiln.queries: " + why;
    }
    r.query.owner = in.anchor;
    r.token = out.request;
    owners.insert(r.owner);
    return {};
}
Done result(const Request& r, uint32_t status, const std::vector<KilnQueryPathPoint>& points = {}) {
    Done d;
    d.request = r;
    auto& out = d.result;
    out.size = sizeof out;
    out.status = status;
    out.moves = r.query.moves | EMF_PATH_WALK;
    out.jump_up = r.query.max_jump_up;
    out.jump_down = r.query.max_jump_down;
    out.width = std::ceil(r.query.width * 2.0f) * 0.5f;
    out.height = std::ceil(r.query.height * 2.0f) * 0.5f;
    if (r.plan.size) {
        out.moves=static_cast<uint16_t>(r.plan.moves); out.jump_up=r.plan.jump_up; out.jump_down=r.plan.jump_down;
        out.width=static_cast<float>(r.plan.horizontal_space); out.height=static_cast<float>(r.plan.vertical_space);
    }
    if (status != EMF_PATH_FOUND || points.empty()) return d;
    const auto& last = points.back().position;  // EMF checks the unabridged route, even when it keeps only 512 points
    const double dx = last.x - r.query.to[0], dz = last.z - r.query.to[2];
    out.reaches = std::hypot(dx, dz) <= 1.5 && std::abs(last.y - r.query.to[1]) <= 3;
    float at[3] = {r.query.from[0], r.query.from[1], r.query.from[2]};
    for (size_t i = 0; i < std::min(points.size(), size_t{512}); ++i) {  // EMF's result format, not a new queue cap
        const auto& p = points[i].position;
        EmfPathPoint v{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z), points[i].raw_move};
        const float x = v.x - at[0], y = v.y - at[1], z = v.z - at[2];
        out.length += std::sqrt(x * x + y * y + z * z);
        at[0] = v.x; at[1] = v.y; at[2] = v.z;
        d.points.push_back(v); d.doors.push_back(points[i].reserved);
    }
    out.count = static_cast<uint32_t>(d.points.size());
    return d;
}
uint32_t status(const KilnQueryPathUpdate& u) {
    switch (u.status) {
        case KQ_FOUND: case KQ_PARTIAL: return EMF_PATH_FOUND;
        case KQ_NO_PATH: return EMF_PATH_NO_PATH;
        case KQ_NO_START: return EMF_PATH_NO_START;
        case KQ_NO_TARGET: return EMF_PATH_NO_TARGET;
        case KQ_ITERATION_LIMIT: return EMF_PATH_TOO_LONG;
        case KQ_OUT_OF_MEMORY: return EMF_PATH_NO_MEMORY;
        case KQ_MALFORMED:
            // Upstream treats PathFound with no points as NO_PATH; other malformed data is no usable answer.
            return u.game_result == 1 && text(u.reason) == "EmptyFoundPath" ? EMF_PATH_NO_PATH : EMF_PATH_OTHER;
        case KQ_CANCELLED: case KQ_OWNER_GONE: case KQ_WORLD_CLOSED: case KQ_OWNER_RETIRED: return EMF_PATH_CANCELLED;
        default: return EMF_PATH_OTHER;
    }
}
void deliver(std::vector<Done>& done, EmfWorld* world) {
    for (auto& d : done) {
        const auto& r = d.request;
        if (!r.cb || !running(r.mod)) continue;
        ContextScope scope(r.mod, world, world != nullptr);
        struct Call { EmfWorld* world; Done* d; } c{world, &d};
        guarded(r.mod, "a path_find callback", [](void* raw) {
            auto& c = *static_cast<Call*>(raw);
            auto& d = *c.d;
            d.result.doors = std::any_of(d.doors.begin(),d.doors.end(),[](auto id) { return id != 0; }) ? d.doors.data() : nullptr;
            d.request.cb(c.world, d.request.id, &d.result, d.points.empty() ? nullptr : d.points.data(), d.request.user);
        }, &c);
    }
}
uint32_t api_path_find(EmfWorld* w, const EmfPathQuery* input, EmfPathCallback cb, void* user) {
    Mod* m = caller_mod(_ReturnAddress());
    auto no = [&](const std::string& why) { refuse(m, "path_find", why.c_str(), true); return 0u; };
    const auto* q = queries();
    if (!q) {
        unsupported(m, "path_find", "kiln.queries path queue is not available");
        return 0;
    }
    if (!input || input->size < v26::kPathQueryV37Size) return no("no query, or its size field is not sizeof(EmfPathQuery)");
    if (!w || w != server_world()) return no("not a server world (a joined game has no path grid: ask on the host or the dedicated server)");
    Request r;
    // EMF zero-initializes the current struct, then copies exactly the supplied prefix (including partial tails).
    std::memcpy(&r.query, input, std::min(static_cast<size_t>(input->size), sizeof r.query));
    if (const auto why = check(r.query); !why.empty()) return no(why);
    if (r.query.as_entity && (!t_ctx.world_cb || t_ctx.world != w || !g_api->on_tick_thread()))
        return no("as_entity: call it from a world callback (on_tick, run_on_world, on_event) on the server world passed to it");
    if (needs_ex(r.query) && !supports_ex(q)) return no(kNoEx);
    // Both snapshot services are any-thread. Keep the owner chosen now, even if native submission waits for Post.
    if (!r.query.owner) r.query.owner = r.query.as_entity ? r.query.as_entity : default_anchor();
    if (!r.query.owner) return no("no owner entity (the game ties a query to one; pass owner, or have a player in the world)");
    r.mod = m;
    r.owner = m && m->owner ? m->owner : g_owner;
    r.cb = cb;
    r.user = user;
    std::lock_guard lock(mutex);
    if (stopping || w != server_world()) return no("the server world is closing");
    if (g_api->on_tick_thread()) {
        if (const auto why = submit(r, q); !why.empty()) return no(why);
    }
    do { r.id = next_id++; } while (!r.id || pending.count(r.id));
    pending.emplace(r.id, r);
    return r.id;
}
bool api_path_cancel(uint32_t id) {
    std::lock_guard lock(mutex);
    auto it = pending.find(id);
    if (it == pending.end() || it->second.cancelled) return false;
    it->second.cancelled = true;
    return true;  // any thread; the native cancel and the callback wait for server Post
}
}  // namespace

void fill_paths(EmfApi* t) { t->path_find = &api_path_find; t->path_cancel = &api_path_cancel; }
void paths_after_step(EmfWorld* w, uint8_t kind) {
    if (kind != EMF_WORLD_SERVER || !w || w != server_world()) return;
    const auto* q = queries();
    if (!q) return;
    std::vector<Done> done;
    {
        std::lock_guard lock(mutex);
        if (stopping) return;
        for (auto it = pending.begin(); it != pending.end();) {
            Request& r = it->second;
            if (r.cancelled || !running(r.mod)) {
                if (r.token) q->path_cancel(r.owner, r.token);
                done.push_back(result(r, EMF_PATH_CANCELLED));
                it = pending.erase(it);
            } else if (!r.token) {
                const std::string why = submit(r, q);
                if (why.empty()) { ++it; continue; }
                refuse(r.mod, "path_find", why.c_str(), true);
                done.push_back(result(r, EMF_PATH_OTHER));
                it = pending.erase(it);
            } else ++it;
        }
        for (KilnOwner owner : owners) {
            for (;;) {
                KilnQueryPathUpdate u{};
                u.size = sizeof u;
                uint32_t needed = 0;
                std::vector<KilnQueryPathPoint> points;
                KilnResult rc;
                if (q->header.size >= offsetof(KilnQueriesApi, path_poll_ex) + sizeof(q->path_poll_ex) && q->path_poll_ex) {
                    KilnQueryPathPlan plan{}; plan.size=sizeof plan;
                    rc=q->path_poll_ex(owner,&u,&plan,nullptr,0,&needed);
                    if (rc == KILN_ERR_BUFFER_TOO_SMALL) {
                        std::vector<KilnQueryPathStep> steps(needed);
                        rc=q->path_poll_ex(owner,&u,&plan,steps.data(),needed,&needed);
                        if (rc == KILN_OK) for (const auto& step : steps) points.push_back({step.position,step.move,step.door});
                    }
                } else {
                    rc = q->path_poll(owner, &u, nullptr, 0, &needed);
                    if (rc == KILN_ERR_BUFFER_TOO_SMALL) {
                        points.resize(needed);
                        rc = q->path_poll(owner, &u, points.data(), needed, &needed);
                    }
                }
                if (rc != KILN_OK) break;
                if (!u.terminal) continue;
                auto it = std::find_if(pending.begin(), pending.end(), [&](const auto& p) {
                    return p.second.owner == owner && p.second.token == u.request;
                });
                if (it == pending.end()) continue;  // terminal for a request cancelled or closed above
                const auto s = status(u);
                if (s == EMF_PATH_OTHER) {
                    const std::string why = "kiln.queries: " + text(u.reason) + " (status " + std::to_string(u.status) + ")";
                    refuse(it->second.mod, "path_find", why.c_str(), true);
                }
                done.push_back(result(it->second, s, points));
                pending.erase(it);
            }
        }
    }
    deliver(done, w);  // no lock; a callback may ask for another path or cancel one
}
void paths_world_stopping() {
    std::vector<Done> done;
    {
        std::lock_guard lock(mutex);
        stopping = true;
        const auto* q = queries();
        for (const auto& [id, r] : pending) {
            if (q && r.token && g_api->on_tick_thread()) q->path_cancel(r.owner, r.token);
            done.push_back(result(r, EMF_PATH_CANCELLED));
        }
        pending.clear();
    }
    deliver(done, nullptr);
}
void paths_world_started() { std::lock_guard lock(mutex); stopping = false; }
void paths_shutdown() {
    std::lock_guard lock(mutex);
    stopping = true;
    pending.clear();  // no callbacks during plugin unload
    if (const auto* q = queries()) for (KilnOwner owner : owners) q->path_retire(owner);
    owners.clear();
}
}  // namespace kemf
