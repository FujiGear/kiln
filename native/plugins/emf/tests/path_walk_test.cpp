// SPDX-License-Identifier: MIT
// Production EMF path adapter on a fake kiln.queries pull queue; no game.
#include "emf_internal.h"
#include "services/kiln_queries.h"
#include "../../../services/queries/path_core.h"  // verify used clearance against the native normalizer itself

#include <cmath>
#include <cstdio>
#include <deque>
#include <map>
#include <thread>

static int checks = 0, failures = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)
namespace kemf {
const KilnApi* g_api;
KilnOwner g_owner = 77;
uint32_t g_side = KILN_SIDE_SERVER;
Services S;
thread_local Context t_ctx;
static Mod mod;
Mod* caller_mod(const void*) { return &mod; }
static std::string why;
void unsupported(const Mod*, const char*, const char* text) { why = text ? text : ""; }
void refuse(const Mod*, const char*, const char* text, bool) { why = text ? text : ""; }
void note_call(const char*) {}
void fill_terrain(EmfApi*) {}
bool guarded(Mod*, const char*, ThunkFn fn, void* data) { fn(data); return true; }
}  // namespace kemf
using namespace kemf;

static uintptr_t server = 0x1000;
static thread_local bool tick_thread = true;
static bool published = true;
static KilnQueriesApi queries;
static uintptr_t KILN_CALL world(uint32_t kind) { return kind == KILN_WORLD_SERVER ? server : 0; }
static bool KILN_CALL on_tick() { return tick_thread; }
static const void* KILN_CALL service(KilnStr name, uint32_t) {
    return published && std::string(name.ptr, name.len) == KILN_QUERIES_SERVICE ? &queries : nullptr;
}
static EmfWorld* W() { return reinterpret_cast<EmfWorld*>(server); }
static bool KILN_CALL exists(KilnEntity e) { return e != 999; }
static KilnEntity first_player = 42;
static KilnResult KILN_CALL list_players(uint32_t, KilnPlayer* out, uint32_t cap, uint32_t* count) {
    *count = 1;
    if (cap) out[0].entity = first_player;
    return cap ? KILN_OK : KILN_ERR_BUFFER_TOO_SMALL;
}
struct Event { KilnQueryPathUpdate update{}; std::vector<KilnQueryPathPoint> points; };
static std::map<KilnOwner, std::deque<Event>> queues;
static std::map<uint64_t, KilnOwner> owners;
static std::vector<KilnQueryPathRequest> requests;
static KilnResult admission_rc = KILN_OK;
static uint32_t admission_status = KQ_PENDING;
static uint64_t next_token = 10000;
static int cancels = 0, retired = 0;
static KilnResult KILN_CALL submit(KilnOwner owner, const KilnQueryPathRequest* req, KilnQueryPathAdmission* out) {
    CHECK(tick_thread && req->size == sizeof *req && out->size == sizeof *out);
    requests.push_back(*req);
    if (admission_rc != KILN_OK) return admission_rc;
    if (admission_status != KQ_PENDING) {
        out->status = admission_status;
        out->reason = {"NativeRefusal", 13};
        return KILN_OK;
    }
    out->ok = 1;
    out->request = ++next_token;
    owners[next_token] = owner;
    Event e;
    e.update.request = next_token;
    queues[owner].push_back(e);
    return KILN_OK;
}
static void answer(uint64_t token, uint32_t status, std::vector<KilnQueryPathPoint> pts = {}, uint32_t raw = 1) {
    Event e;
    e.update.request = token;
    e.update.terminal = 1;
    e.update.status = status;
    e.update.game_result = raw;
    e.update.ok = status == KQ_FOUND || status == KQ_PARTIAL;
    e.update.reaches_target = status == KQ_FOUND;
    e.update.point_count = static_cast<uint32_t>(pts.size());
    e.update.reason = {"NativeOutcome", 13};
    e.points = std::move(pts);
    queues[owners[token]].push_back(std::move(e));
}
static KilnResult KILN_CALL cancel(KilnOwner owner, uint64_t token) {
    CHECK(tick_thread && owners[token] == owner);
    ++cancels;
    answer(token, KQ_CANCELLED, {}, KILN_QUERY_PATH_NO_GAME_RESULT);
    return KILN_OK;
}
static KilnResult KILN_CALL poll(KilnOwner owner, KilnQueryPathUpdate* out, KilnQueryPathPoint* pts, uint32_t cap, uint32_t* needed) {
    auto& q = queues[owner];
    *needed = 0;
    if (q.empty()) return KILN_ERR_NOT_FOUND;
    const Event& e = q.front();
    *needed = static_cast<uint32_t>(e.points.size());
    if (*needed > cap) return KILN_ERR_BUFFER_TOO_SMALL;
    *out = e.update;
    for (uint32_t i = 0; i < *needed; ++i) pts[i] = e.points[i];
    q.pop_front();
    return KILN_OK;
}
static KilnQueryPathRequestEx last_ex{};
static std::map<uint64_t,KilnQueryPathPlan> plans;
static KilnResult KILN_CALL submit_ex(KilnOwner owner,const KilnQueryPathRequestEx* in,KilnQueryPathAdmissionEx* out) {
    CHECK(in->size==sizeof *in && out->size==sizeof *out);
    last_ex=*in;out->admission.size=sizeof out->admission;
    auto rc=submit(owner,&in->path,&out->admission);
    out->plan.size=sizeof out->plan;out->plan.entity=in->as_entity;out->plan.state=in->as_state;
    out->plan.moves=in->moves|KILN_PATH_WALK|(in->as_entity?KILN_PATH_DOOR:0);
    out->plan.jump_up=in->jump_up;out->plan.jump_down=in->jump_down;
    out->plan.horizontal_space=in->as_entity?1.5:in->path.horizontal_space;out->plan.vertical_space=in->as_entity?3:in->path.vertical_space;
    plans[out->admission.request]=out->plan;return rc;
}
static KilnResult KILN_CALL poll_ex(KilnOwner owner,KilnQueryPathUpdate* out,KilnQueryPathPlan* plan,KilnQueryPathStep* steps,uint32_t cap,uint32_t* needed) {
    std::vector<KilnQueryPathPoint> points(cap);
    const auto rc=poll(owner,out,points.data(),cap,needed);if(rc!=KILN_OK)return rc;
    *plan=plans[out->request];for(uint32_t i=0;i<*needed;++i){steps[i]={};steps[i].position=points[i].position;steps[i].move=points[i].raw_move;steps[i].door=points[i].raw_move==5?888:0;}
    return rc;
}
static KilnResult KILN_CALL retire(KilnOwner) { ++retired; return KILN_OK; }
struct Result { EmfWorld* world; uint32_t id; EmfPathResult result; std::vector<EmfPathPoint> points; std::vector<uint32_t> doors; };
static std::vector<Result> results;
static void done(EmfWorld* w, uint32_t id, const EmfPathResult* r, const EmfPathPoint* pts, void* user) {
    CHECK(user == &results && t_ctx.world == w && t_ctx.world_cb == (w != nullptr));
    Result copy{w, id, *r, {}, {}};
    if (r->count) copy.points.assign(pts, pts + r->count);
    if (r->doors) copy.doors.assign(r->doors,r->doors+r->count);
    results.push_back(std::move(copy));
}
static EmfPathQuery query() {
    EmfPathQuery q{};
    q.size = sizeof q;
    q.owner = 55;
    q.from[0] = 1;
    q.to[0] = 11;
    return q;
}
static KilnQueryPathPoint point(double x, double y = 0, double z = 0) { return {{x, y, z}, 0, 0}; }

int main() {
    KilnApi api{};
    api.world = &world;
    api.service = &service;
    api.on_tick_thread = &on_tick;
    g_api = &api;
    mod.id = "path-test";
    mod.owner = 101;
    mod.status = EMF_MOD_LOADED;
    queries.header.size = sizeof queries;
    queries.path_submit = &submit;
    queries.path_cancel = &cancel;
    queries.path_poll = &poll;
    queries.path_retire = &retire;
    KilnWorldApi world_api{};
    world_api.exists = &exists;
    S.world = &world_api;
    KilnPlayersApi player_api{};
    player_api.header.size = sizeof player_api;
    player_api.list = &list_players;
    S.players = &player_api;
    EmfApi t{};
    fill_v40(&t);
    fill_paths(&t);
    CHECK(t.path_find && t.path_cancel);

    // Versioned query prefixes, used values, copied input, no inline result.
    for (uint32_t size : {52u, 56u, 60u}) {
        auto q = query();
        q.size = size;
        q.width = 1.1f;
        q.height = 2.1f;
        q.max_jump_up = 3;
        q.max_jump_down = 4;
        auto bytes = std::make_unique<uint8_t[]>(size);
        std::memcpy(bytes.get(), &q, size);
        const auto before = results.size();
        const uint32_t id = t.path_find(W(), reinterpret_cast<EmfPathQuery*>(bytes.get()), &done, &results);
        CHECK(id != 0 && results.size() == before);
        CHECK(std::memcmp(bytes.get(), &q, size) == 0);
        if (!id) continue;
        CHECK(requests.back().anchor == 55 && requests.back().max_iterations == 2000);
        CHECK(requests.back().horizontal_space == 1.5 && requests.back().vertical_space == 2.5);
        q.to[0] = 199;  // cannot alter the admitted request
        answer(next_token, KQ_FOUND, {point(4), point(7), point(11)});
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(results.size() == before + 1);
        if (results.size() != before + 1) continue;
        const auto& r = results.back();
        CHECK(r.id == id && r.world == W() && r.result.size == 48 && r.result.status == EMF_PATH_FOUND);
        CHECK(r.result.reaches == 1 && r.result.count == 3 && r.result.length == 10 && r.points.back().x == 11);
        CHECK(r.result.moves == EMF_PATH_WALK && r.result.jump_up == 3 && r.result.jump_down == 4);
        CHECK(r.result.width == 1.5f && r.result.height == 2.5f && r.result.doors == nullptr);
        CHECK(!t.path_cancel(id));
    }
    // Used clearance must be what the native normalizer really planned with, including tiny positive EMF widths.
    {
        auto q = query(); q.width = q.height = 1e-12f;
        const uint32_t id = t.path_find(W(), &q, &done, &results);
        kq::PathParams native;
        CHECK(id != 0 && kq::path_params(requests.back(), &native));
        answer(next_token, KQ_FOUND, {point(11)});
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(results.back().result.width == 0.5f && results.back().result.height == 0.5f);
        CHECK(results.back().result.width == native.hspace * 0.5f && results.back().result.height == native.vspace * 0.5f);
    }
    // Unknown/unsupported options are synchronous refusals, never walking fallbacks.
    {
        const auto submitted = requests.size();
        for (uint16_t moves : {uint16_t{EMF_PATH_JUMP_UP}, uint16_t{EMF_PATH_JUMP_DOWN}, uint16_t{EMF_PATH_JUMP_ACROSS},
                               uint16_t{EMF_PATH_OPEN_DOOR}, uint16_t{EMF_PATH_SWIM}, uint16_t{0x8000}}) {
            auto q = query(); q.moves = moves;
            CHECK(t.path_find(W(), &q, &done, &results) == 0 && !why.empty());
        }
        auto unsupported=query(); unsupported.moves=EMF_PATH_SWIM;
        tick_thread=false; CHECK(!t.path_find(W(),&unsupported,nullptr,nullptr)); tick_thread=true;
        for (uint32_t state : {EMF_PATH_AS_CALM, EMF_PATH_AS_GUARD, 2u, UINT32_MAX}) {
            for (uint32_t entity : {0u, 4242u}) {
                if (state == 0 && entity == 0) continue;
                auto q = query(); q.as_state = state; q.as_entity = entity;
                CHECK(t.path_find(W(), &q, &done, &results) == 0 && !why.empty());
            }
        }
        auto q = query(); q.width = NAN;
        CHECK(t.path_find(W(), &q, &done, &results) == 0);
        q = query(); q.height = -1;
        CHECK(t.path_find(W(), &q, &done, &results) == 0);
        q = query(); q.max_nodes = 20001;
        CHECK(t.path_find(W(), &q, &done, &results) == 0);
        q = query(); q.size = 51;
        CHECK(t.path_find(W(), &q, &done, &results) == 0);
        CHECK(t.path_find(W(), nullptr, &done, &results) == 0);
        q = query();
        CHECK(t.path_find(nullptr, &q, &done, &results) == 0);
        CHECK(requests.size() == submitted);
    }
    // EMF copies partial extension bytes into an otherwise zeroed struct; never read past the supplied prefix.
    for (uint32_t size : {53u, 55u, 57u, 59u}) {
        auto q = query(); q.size = size;
        auto bytes = std::make_unique<uint8_t[]>(size);
        std::memcpy(bytes.get(), &q, size);
        const size_t partial = size < 56 ? 52 : 56;
        std::memset(bytes.get() + partial, 0xff, size - partial);
        const uint32_t id = t.path_find(W(), reinterpret_cast<EmfPathQuery*>(bytes.get()), nullptr, nullptr);
        CHECK(id == 0 && !why.empty());
    }
    // Native refusals retain their why and make no synchronous callback.
    for (uint32_t status : {KQ_QUEUE_FULL, KQ_IDENTITY_UNAVAILABLE, KQ_OUT_OF_GRID}) {
        admission_status = status;
        auto q = query();
        const auto count = results.size();
        CHECK(t.path_find(W(), &q, &done, &results) == 0 && results.size() == count);
        CHECK(why.find("NativeRefusal") != std::string::npos);
    }
    admission_status = KQ_PENDING;
    for (auto rc : {KILN_ERR_INVALID_ARGUMENT, KILN_ERR_UNAVAILABLE, KILN_ERR_REVOKED, KILN_ERR_WRONG_THREAD}) {
        admission_rc = rc;
        auto q = query();
        CHECK(t.path_find(W(), &q, &done, &results) == 0 && why.find("kiln.queries") != std::string::npos);
    }
    admission_rc = KILN_OK;
    // Owner 0 uses the first player; no player is a refusal, not a fabricated anchor.
    {
        auto q = query(); q.owner = 0;
        S.players = nullptr;
        CHECK(t.path_find(W(), &q, &done, &results) == 0 && why.find("no owner") != std::string::npos);
        S.players = &player_api;
        const uint32_t id = t.path_find(W(), &q, nullptr, nullptr);
        CHECK(id != 0 && requests.back().anchor == 42);
        answer(next_token, KQ_FOUND, {point(11)});
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(!t.path_cancel(id));
    }
    // The default anchor is resolved at the call, not changed by a roster update before deferred submission.
    {
        auto q = query(); q.owner = 0;
        tick_thread = false;
        const uint32_t id = t.path_find(W(), &q, nullptr, nullptr);
        tick_thread = true;
        first_player = 43;
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(id != 0 && requests.back().anchor == 42);
        CHECK(t.path_cancel(id));
        paths_after_step(W(), EMF_WORLD_SERVER);
        first_player = 42;
    }
    // Result mapping, including a closest route, native caps, deadlines and unsupported traversal.
    for (auto [native, emf] : {std::pair{KQ_PARTIAL, EMF_PATH_FOUND}, {KQ_NO_PATH, EMF_PATH_NO_PATH},
         {KQ_NO_START, EMF_PATH_NO_START}, {KQ_NO_TARGET, EMF_PATH_NO_TARGET}, {KQ_ITERATION_LIMIT, EMF_PATH_TOO_LONG},
         {KQ_OUT_OF_MEMORY, EMF_PATH_NO_MEMORY}, {KQ_OWNER_GONE, EMF_PATH_CANCELLED}, {KQ_TIMED_OUT, EMF_PATH_OTHER},
         {KQ_TRUNCATED, EMF_PATH_OTHER}, {KQ_UNSUPPORTED, EMF_PATH_OTHER}, {KQ_MALFORMED, EMF_PATH_OTHER}}) {
        auto q = query(); q.closest = 1;
        const uint32_t id = t.path_find(W(), &q, &done, &results);
        CHECK(id != 0 && requests.back().closest_fallback == 1);
        answer(next_token, native, {point(4)}, KILN_QUERY_PATH_NO_GAME_RESULT);
        const auto before = results.size();
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(results.size() == before + 1 && results.back().result.status == emf);
        if (native == KQ_PARTIAL) CHECK(results.back().result.reaches == 0 && results.back().result.count == 1);
        else CHECK(results.back().result.count == 0 && results.back().points.empty());
        if (emf == EMF_PATH_OTHER) CHECK(why.find("NativeOutcome") != std::string::npos);
        CHECK(!t.path_cancel(id));
    }
    // EMF's 512-point result prefix and length include from -> first, but reaches uses the whole route.
    {
        auto q = query();
        const uint32_t id = t.path_find(W(), &q, &done, &results);
        std::vector<KilnQueryPathPoint> points;
        for (int i = 1; i <= 600; ++i) points.push_back(point(i <= 512 ? 1 : 11));
        answer(next_token, KQ_FOUND, std::move(points));
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(id != 0 && results.back().result.count == 512 && results.back().result.length == 0);
        CHECK(results.back().result.reaches == 1 && results.back().points.back().x == 1);
    }
    // An empty game PathFound is NO_PATH, as upstream, not a successful empty route.
    {
        auto q = query();
        const uint32_t id = t.path_find(W(), &q, &done, &results);
        answer(next_token, KQ_MALFORMED);
        queues[owners[next_token]].back().update.reason = {"EmptyFoundPath", 14};
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(id != 0 && results.back().result.status == EMF_PATH_NO_PATH && results.back().result.count == 0);
    }
    // Cancellation on another thread wins over a terminal result waiting in the native FIFO.
    {
        auto q = query();
        const uint32_t id = t.path_find(W(), &q, &done, &results);
        answer(next_token, KQ_FOUND, {point(11)});
        bool cancelled = false;
        std::thread thread([&] { tick_thread = false; cancelled = t.path_cancel(id); });
        thread.join();
        const auto before = results.size();
        CHECK(cancelled && !t.path_cancel(id) && results.size() == before);
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(results.size() == before + 1 && results.back().id == id && results.back().result.status == EMF_PATH_CANCELLED);
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(results.size() == before + 1);
    }
    // Any-thread asks are copied and submitted from Post; a native rejection there answers OTHER once.
    {
        auto q = query();
        uint32_t id = 0;
        const auto submitted = requests.size();
        std::thread thread([&] { tick_thread = false; id = t.path_find(W(), &q, &done, &results); });
        thread.join();
        q.to[0] = 90;
        CHECK(id != 0 && requests.size() == submitted);
        paths_after_step(W(), EMF_WORLD_CLIENT);
        CHECK(requests.size() == submitted);
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(requests.size() == submitted + 1 && requests.back().to.x == 11);
        answer(next_token, KQ_FOUND, {point(11)});
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(results.back().id == id && results.back().result.reaches == 1);
        tick_thread = false;
        id = t.path_find(W(), &q, &done, &results);
        tick_thread = true;
        admission_status = KQ_QUEUE_FULL;
        const auto before = results.size();
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(id != 0 && results.size() == before + 1 && results.back().result.status == EMF_PATH_OTHER);
        admission_status = KQ_PENDING;
    }
    // Cancellation before deferred admission never creates a native query; callbacks can reenter the API.
    {
        auto q = query();
        tick_thread = false;
        const uint32_t id = t.path_find(W(), &q, &done, &results);
        CHECK(id != 0 && t.path_cancel(id) && !t.path_cancel(id));
        tick_thread = true;
        const auto submitted = requests.size(), before = results.size();
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(requests.size() == submitted && results.size() == before + 1 && results.back().result.status == EMF_PATH_CANCELLED);
        struct Restart { EmfApi* api; uint32_t next = 0; } restart{&t};
        const uint32_t first = t.path_find(W(), &q, [](EmfWorld* w, uint32_t id, const EmfPathResult*, const EmfPathPoint*, void* raw) {
            auto& r = *static_cast<Restart*>(raw);
            CHECK(!r.api->path_cancel(id));
            auto q = query();
            r.next = r.api->path_find(w, &q, nullptr, nullptr);
        }, &restart);
        answer(next_token, KQ_FOUND, {point(11)});
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(first != 0 && restart.next != 0 && restart.next != first && t.path_cancel(restart.next));
        paths_after_step(W(), EMF_WORLD_SERVER);
    }
    // Extended native planning: profiles, Guard, all traversal kinds and per-point door lifetimes.
    queries.path_submit_ex=&submit_ex;queries.path_poll_ex=&poll_ex;
    {
        auto q=query();q.as_entity=909;
        CHECK(!t.path_find(W(),&q,&done,&results)); // profiles require a server world callback
        ContextScope context(&mod,W(),true);
        for(uint32_t size:{52u,56u,60u}) {
            q=query();q.size=size;q.owner=0;q.as_entity=909;q.as_state=size==60?EMF_PATH_AS_GUARD:0;
            q.moves=EMF_PATH_JUMP_UP|EMF_PATH_JUMP_DOWN|EMF_PATH_JUMP_ACROSS|EMF_PATH_OPEN_DOOR|EMF_PATH_SWIM;
            q.max_jump_up=3;q.max_jump_down=7;
            auto bytes=std::make_unique<uint8_t[]>(size);std::memcpy(bytes.get(),&q,size);
            const uint32_t id=t.path_find(W(),reinterpret_cast<EmfPathQuery*>(bytes.get()),&done,&results);
            CHECK(id && last_ex.as_entity==(size>=56?909u:0u) && last_ex.as_state==(size==60?1u:0u));
            CHECK(last_ex.path.anchor==(size>=56?909u:42u) && last_ex.timeout_ms==10000 && (last_ex.flags&KILN_PATH_EXCLUDE_CLOSED_DOORS));
            std::vector<KilnQueryPathPoint> route;for(uint32_t move:{0u,2u,3u,4u,5u,6u}){auto p=point(11);p.raw_move=move;route.push_back(p);}
            answer(next_token,KQ_FOUND,std::move(route));paths_after_step(W(),EMF_WORLD_SERVER);
            const auto& r=results.back();CHECK(r.id==id && r.result.count==6 && r.result.reaches);
            CHECK(r.points[1].move==2 && r.points[4].move==5 && r.points[5].move==6);
            CHECK(r.doors==std::vector<uint32_t>({0,0,0,0,888,0}));
            CHECK(r.result.moves==(q.moves|EMF_PATH_WALK) && r.result.jump_up==3 && r.result.jump_down==7);
            if(size>=56)CHECK(r.result.width==1.5 && r.result.height==3);
        }
        q=query();q.as_entity=909;const auto id=t.path_find(W(),&q,&done,&results);
        CHECK(id && t.path_cancel(id));paths_after_step(W(),EMF_WORLD_SERVER);
        CHECK(results.back().result.status==EMF_PATH_CANCELLED && results.back().result.width==1.5 && results.back().result.moves==(EMF_PATH_WALK|EMF_PATH_OPEN_DOOR));
    }
    // Cancelled before Post: the basic plan is still the requested one, without a native admission record.
    {
        auto q=query();q.moves=EMF_PATH_SWIM;q.max_jump_up=2;tick_thread=false;
        auto id=t.path_find(W(),&q,&done,&results);CHECK(id && t.path_cancel(id));tick_thread=true;
        paths_after_step(W(),EMF_WORLD_SERVER);
        CHECK(results.back().id==id && results.back().result.status==EMF_PATH_CANCELLED &&
              results.back().result.moves==(EMF_PATH_SWIM|EMF_PATH_WALK) && results.back().result.jump_up==2);
    }
    // Teardown answers once with a null world; stopped mods and shutdown receive nothing.
    {
        auto q = query();
        const uint32_t id = t.path_find(W(), &q, &done, &results);
        const auto before = results.size();
        paths_world_stopping();
        CHECK(results.size() == before + 1 && results.back().id == id && results.back().world == nullptr);
        CHECK(results.back().result.status == EMF_PATH_CANCELLED && !t.path_cancel(id));
        CHECK(t.path_find(W(), &q, &done, &results) == 0);
        paths_world_started();
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(results.size() == before + 1);
        const uint32_t stopped = t.path_find(W(), &q, &done, &results);
        mod.status = EMF_MOD_DISABLED;
        paths_after_step(W(), EMF_WORLD_SERVER);
        CHECK(!t.path_cancel(stopped) && results.size() == before + 1);
        mod.status = EMF_MOD_LOADED;
        CHECK(t.path_find(W(), &q, &done, &results) != 0);
        paths_shutdown();
        CHECK(retired == 1 && results.size() == before + 1 && cancels > 0);
    }
    std::printf("path_walk_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
