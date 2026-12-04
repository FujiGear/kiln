// SPDX-License-Identifier: MIT
// kiln.tasks' lifecycle edges through the binding (src/tasks.cpp Service): the live server session snapshot that
// AFTER_STEP captures whole, Post edges (KilnTickInfo.step, strictly increasing, never 0), the session's STOPPING,
// no server world, and the process exit. Over the host test platform; built twice by test-tasks.sh (ASan/UBSan, TSan).
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <set>
#include <string>
#include <thread>

#include "tasks.h"
#include "tasks_platform_host.h"
#include "tasks_test_support.h"
#include <unordered_set>

using namespace kiln::tasks;
using kiln::tasks::test::check;
using kiln::tasks::test::Gate;
using kiln::tasks::test::HostPlatform;

namespace kiln::tasks {
Platform& default_platform() {
    static auto* host = new HostPlatform;  // never used: every pool here gets an explicit platform
    return *host;
}
}  // namespace kiln::tasks

namespace {

class Env : public ServiceEnv {
public:
    bool on_tick_or_world_thread() override { return false; }
    bool owner_alive(KilnOwner owner) override { return owner != 0; }
    std::string owner_name(KilnOwner owner) override { return "mod." + std::to_string(owner); }
};

struct Job {
    std::atomic<int> body_runs{0}, done_calls{0};
    std::atomic<uint32_t> done_state{0}, saw_cancel{0};
    Gate release;
    bool block = false;
};

void KILN_CALL body(const KilnTaskRun* run, void* user) {
    auto* j = static_cast<Job*>(user);
    j->body_runs.fetch_add(1);
    if (j->block) j->release.wait();
    j->saw_cancel.store(run->cancelled(run));
}
void KILN_CALL done(KilnHandle, uint32_t state, void* user) {
    auto* j = static_cast<Job*>(user);
    j->done_state.store(state);
    j->done_calls.fetch_add(1);
}

template <class F>
bool until(F pred, int ms = 5000) {
    for (int i = 0; i < ms * 10 && !pred(); ++i) std::this_thread::sleep_for(std::chrono::microseconds(100));
    return pred();
}

KilnTaskInfo after_step(const char* name) {
    KilnTaskInfo i{};
    i.size = sizeof(KilnTaskInfo);
    i.flags = KILN_TASK_AFTER_STEP;
    i.name = {name, std::strlen(name)};
    return i;
}

PoolConfig config() {
    PoolConfig c;
    c.normal_workers = 2;
    c.long_running_workers = 1;
    return c;
}

KILN_TASKS_TEST(no_server_world) {
    HostPlatform p;
    Env env;
    Pool pool(config(), &p);
    Service s(pool, env);
    const KilnTaskInfo i = after_step("needs a world");
    Job j;
    KilnHandle h = 9;
    uint32_t why = 0;
    check(s.submit(1, &i, &body, &done, &j, &h, &why) == KILN_ERR_UNAVAILABLE && why == KILN_TASK_REFUSAL_NO_SERVER_WORLD &&
              h == 0,
          "before any server session: UNAVAILABLE + NO_SERVER_WORLD");
    s.session_started(1);
    s.session_stopping(1);
    h = 9;
    check(s.submit(1, &i, &body, &done, &j, &h, &why) == KILN_ERR_UNAVAILABLE && why == KILN_TASK_REFUSAL_NO_SERVER_WORLD,
          "after the session stopped (main menu): NO_SERVER_WORLD");
    KilnTaskInfo plain = i;
    plain.flags = 0;
    j.release.open();
    check(s.submit(1, &plain, &body, &done, &j, &h, nullptr) == KILN_OK, "a plain task needs no world");
    check(until([&] { return j.done_calls.load() == 1; }), "and runs");
}

KILN_TASKS_TEST(after_step_runs_after_the_next_edge) {
    HostPlatform p;
    Env env;
    Pool pool(config(), &p);
    Service s(pool, env);
    s.session_started(1);
    check(s.post_edge(1, 10), "edge 10 of session 1");
    const KilnTaskInfo i = after_step("next step");
    Job j;
    KilnHandle h = 0;
    check(s.submit(1, &i, &body, &done, &j, &h, nullptr) == KILN_OK, "AFTER_STEP accepted in a live session");
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    check(j.body_runs.load() == 0, "it does not run before a later Post edge");
    check(s.post_edge(1, 11), "edge 11");
    check(until([&] { return j.done_calls.load() == 1; }) && j.done_state.load() == KILN_TASK_COMPLETED,
          "the next edge of its session runs it");
    // a task accepted before the session's first edge waits for that first edge
    s.session_started(2);
    Job k;
    KilnHandle hk = 0;
    s.submit(1, &i, &body, &done, &k, &hk, nullptr);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    check(k.body_runs.load() == 0, "accepted before session 2's first edge: waits");
    check(s.post_edge(2, 12), "session 2's first edge");
    check(until([&] { return k.done_calls.load() == 1; }) && k.done_state.load() == KILN_TASK_COMPLETED, "runs");
}

KILN_TASKS_TEST(stopping_cancels_never_carries_over) {
    HostPlatform p;
    Env env;
    Pool pool(config(), &p);
    Service s(pool, env);
    s.session_started(1);
    s.post_edge(1, 5);
    const KilnTaskInfo i = after_step("in session 1");
    Job j;
    KilnHandle h = 0;
    s.submit(1, &i, &body, &done, &j, &h, nullptr);
    s.session_stopping(1);
    check(until([&] { return j.done_calls.load() == 1; }) && j.done_state.load() == KILN_TASK_CANCELLED,
          "the session's STOPPING cancels it; its done says CANCELLED");
    s.session_started(2);
    s.post_edge(2, 6);
    s.post_edge(2, 7);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    check(j.body_runs.load() == 0, "it never runs in the next world");
}

// Note B: edges are KilnTickInfo.step: > 0, strictly increasing within the live session; anything else is refused.
KILN_TASKS_TEST(edges_validated) {
    HostPlatform p;
    Env env;
    Pool pool(config(), &p);
    Service s(pool, env);
    check(!s.post_edge(1, 1), "no live session: refused");
    s.session_started(1);
    check(!s.post_edge(1, 0), "step 0: refused");
    check(s.post_edge(1, 10), "step 10 accepted");
    check(!s.post_edge(1, 10) && !s.post_edge(1, 9), "a repeated or older step: refused");
    check(!s.post_edge(2, 11), "an edge of a session that is not the live one: refused");
    check(s.refused_edges() == 5 && s.snapshot().edge == 10 && s.snapshot().session == 1 && s.snapshot().live,
          "refusals counted; the snapshot is unchanged");
}

// Note A: AFTER_STEP captures (session, edge, live) as ONE snapshot. The tick moves through sessions whose edges are
// in disjoint ranges (session s: s*1000+1 ..); a reader must never see an edge of another session than its session.
KILN_TASKS_TEST(snapshot_is_consistent) {
    HostPlatform p;
    Env env;
    Pool pool(config(), &p);
    Service s(pool, env);
    std::atomic<bool> stop{false};
    std::atomic<uint64_t> torn{0}, reads{0};
    std::thread tick([&] {
        for (uint32_t session = 1; session <= 200; ++session) {
            // let the reader in between two sessions (bounded), so reads overlap every transition
            const uint64_t seen = reads.load();
            const auto until_ = std::chrono::steady_clock::now() + std::chrono::milliseconds(20);
            while (reads.load() == seen && std::chrono::steady_clock::now() < until_) std::this_thread::yield();
            s.session_started(session);
            for (uint64_t e = 1; e <= 20; ++e) s.post_edge(session, uint64_t{session} * 1000 + e);
            s.session_stopping(session);
        }
        stop = true;
    });
    std::thread reader([&] {
        while (!stop.load()) {
            const Service::Snapshot snap = s.snapshot();
            reads++;
            if (snap.edge != 0 && snap.edge / 1000 != snap.session) torn++;
        }
    });
    tick.join();
    reader.join();
    check(reads.load() > 0 && torn.load() == 0,
          "no snapshot pairs a session with another session's edge (" + std::to_string(torn.load()) + " torn of " +
              std::to_string(reads.load()) + ")");
}

// The capture window forced open: a task that captured (session 1, edge 10) while the tick stops session 1 and starts
// session 2 is cancelled at once; one whose window saw only a newer edge of its own session is ready at once.
KILN_TASKS_TEST(capture_window) {
    for (const bool next_session : {true, false}) {
        HostPlatform p;
        Env env;
        Pool pool(config(), &p);
        Service s(pool, env);
        s.session_started(1);
        s.post_edge(1, 10);
        s.set_test_hook([&](Service::Point at) {
            if (at != Service::Point::AfterCapture) return;
            if (next_session) {
                s.session_stopping(1);
                s.session_started(2);
                s.post_edge(2, 11);
            } else {
                s.post_edge(1, 11);
            }
        });
        const KilnTaskInfo i = after_step("raced");
        Job j;
        KilnHandle h = 0;
        check(s.submit(1, &i, &body, &done, &j, &h, nullptr) == KILN_OK, "accepted");
        s.set_test_hook(nullptr);
        if (next_session) {
            check(until([&] { return j.done_calls.load() == 1; }) && j.done_state.load() == KILN_TASK_CANCELLED &&
                      j.body_runs.load() == 0,
                  "its session ended inside the window: cancelled at once, never run in session 2");
        } else {
            check(until([&] { return j.done_calls.load() == 1; }) && j.done_state.load() == KILN_TASK_COMPLETED,
                  "a newer edge of its own session inside the window is not lost: it runs");
        }
    }
}

KILN_TASKS_TEST(exit_signals_and_refuses) {
    HostPlatform p;
    Env env;
    Pool pool(config(), &p);
    Service s(pool, env);
    s.session_started(1);
    s.post_edge(1, 1);
    KilnTaskInfo plain = after_step("running");
    plain.flags = 0;
    Job running;
    running.block = true;
    KilnHandle hr = 0;
    s.submit(1, &plain, &body, &done, &running, &hr, nullptr);
    check(until([&] { return running.body_runs.load() == 1; }), "a body runs");
    const KilnTaskInfo waiting_info = after_step("waiting");
    Job waiting;
    KilnHandle hw = 0;
    s.submit(2, &waiting_info, &body, &done, &waiting, &hw, nullptr);
    s.exiting();
    uint32_t why = 0;
    KilnHandle h = 1;
    Job late;
    check(s.submit(1, &plain, &body, &done, &late, &h, &why) == KILN_ERR_UNAVAILABLE && why == KILN_TASK_REFUSAL_SHUTDOWN,
          "after exiting(): SHUTDOWN");
    running.release.open();
    check(until([&] { return running.done_calls.load() == 1; }) && running.saw_cancel.load() == 1,
          "the running body was signalled");
    check(until([&] { return waiting.done_calls.load() == 1; }) && waiting.done_state.load() == KILN_TASK_CANCELLED,
          "a waiting AFTER_STEP task was cancelled (its done ran here; at a real exit it may not)");
}

// A plugin's retry loop (a body that resubmits itself AFTER_STEP until its work is done: the native way to wait for a
// later step) meets its owner's drain, as an unload does. The copy waiting for its edge is cancelled (its done says
// CANCELLED); the running body sees cancelled(), and its own resubmit, made after its check, is refused OWNER_SEALED.
// That refusal is the drain's answer, not a fault: the body returns as usual (COMPLETED), nothing faults or is
// quarantined, and the owner is quiescent at once after.
struct Retry {
    Service* s = nullptr;
    Gate release;
    Job spare;  // the user of a resubmit the drain should have refused (never accepted)
    std::atomic<int> done_calls{0};
    std::atomic<uint32_t> done_state{0}, saw_cancel{0}, why{99};
    std::atomic<KilnResult> resubmit{KILN_OK};
    std::atomic<KilnHandle> next{77};
};
void KILN_CALL retry_body(const KilnTaskRun* run, void* user) {
    auto* r = static_cast<Retry*>(user);
    r->release.wait();  // the drain lands here, after the round's check of cancelled()
    r->saw_cancel.store(run->cancelled(run));
    const KilnTaskInfo i = after_step("retry");
    KilnHandle h = 77;
    uint32_t why = 99;
    r->resubmit.store(r->s->submit(run->owner, &i, &body, &done, &r->spare, &h, &why));
    r->why.store(why);
    r->next.store(h);
}
void KILN_CALL retry_done(KilnHandle, uint32_t state, void* user) {
    auto* r = static_cast<Retry*>(user);
    r->done_state.store(state);
    r->done_calls.fetch_add(1);
}

KILN_TASKS_TEST(drain_meets_an_after_step_retry_quietly) {
    HostPlatform p;
    Env env;
    Pool pool(config(), &p);
    Service s(pool, env);
    s.session_started(1);
    s.post_edge(1, 1);
    const KilnTaskInfo waits = after_step("retry");
    Job waiting;
    KilnHandle hw = 0;
    check(s.submit(1, &waits, &body, &done, &waiting, &hw, nullptr) == KILN_OK, "a retry waits for its next edge");
    KilnTaskInfo plain = after_step("retry");
    plain.flags = 0;
    Retry running;
    running.s = &s;
    KilnHandle hr = 0;
    check(s.submit(1, &plain, &retry_body, &retry_done, &running, &hr, nullptr) == KILN_OK, "a retry runs");
    check(until([&] {
              uint32_t st = 0;
              s.status(1, hr, &st);
              return st == KILN_TASK_RUNNING;
          }),
          "its body is running");
    uint32_t left = 0;
    check(s.drain_owner(1, 0, &left) == KILN_OK && left >= 1, "the owner's drain: sealed, the running body outstanding");
    check(until([&] { return waiting.done_calls.load() == 1; }) && waiting.done_state.load() == KILN_TASK_CANCELLED &&
              waiting.body_runs.load() == 0,
          "the retry waiting for its edge is cancelled, its done says CANCELLED, its body never runs");
    running.release.open();
    check(until([&] { return running.done_calls.load() == 1; }), "the running retry returns");
    check(running.saw_cancel.load() == 1, "it saw cancelled()");
    check(running.resubmit.load() == KILN_ERR_UNAVAILABLE && running.why.load() == KILN_TASK_REFUSAL_OWNER_SEALED &&
              running.next.load() == 0 && running.spare.body_runs.load() == 0,
          "its resubmit is refused UNAVAILABLE + OWNER_SEALED and nothing was accepted (got " +
              std::to_string(running.resubmit.load()) + "/" + std::to_string(running.why.load()) + ")");
    check(running.done_state.load() == KILN_TASK_COMPLETED, "the refusal is no fault: the body's done says COMPLETED");
    const kiln::tasks_stats::Totals t = pool.stats_store().totals(0);
    check(!t.unavailable && t.faulted == 0 && t.faults == 0, "no fault counted, no fault recorded");
    check(s.drain_owner(1, 5000, &left) == KILN_OK && left == 0, "the owner is quiescent");
    Job other;
    KilnHandle ho = 0;
    check(s.submit(2, &plain, &body, &done, &other, &ho, nullptr) == KILN_OK &&
              until([&] { return other.done_calls.load() == 1; }),
          "another owner's tasks run on: nothing was quarantined");
}


// ---- submit_in (#82): a task bound to a world's session; AFTER_STEP follows that world's edges ----
KILN_TASKS_TEST(submit_in_binds_a_world_session) {
    HostPlatform p;
    Env env;
    Pool pool(config(), &p);
    Service s(pool, env);
    const KilnTaskInfo i = after_step("client step");
    KilnTaskInfo plain = i;
    plain.flags = 0;
    Job none;
    KilnHandle h = 9;
    uint32_t why = 0;
    check(s.submit_in(1, &i, KILN_WORLD_CLIENT, 0, &body, &done, &none, &h, &why) == KILN_ERR_UNAVAILABLE &&
              why == KILN_TASK_REFUSAL_NO_WORLD && h == 0,
          "no client world: UNAVAILABLE + NO_WORLD");
    check(s.submit_in(1, &plain, KILN_WORLD_CLIENT, 0, &body, &done, &none, &h, &why) == KILN_ERR_UNAVAILABLE &&
              why == KILN_TASK_REFUSAL_NO_WORLD,
          "a plain task bound to a world that is not there: NO_WORLD too");
    check(s.submit_in(1, &i, KILN_WORLD_PREDICTION, 0, &body, &done, &none, &h, &why) == KILN_ERR_INVALID_ARGUMENT &&
              why == KILN_TASK_REFUSAL_ARGUMENT,
          "the prediction world: ARGUMENT");
    s.session_started(KILN_WORLD_SERVER, 1);
    s.session_started(KILN_WORLD_CLIENT, 4);
    s.post_edge(KILN_WORLD_CLIENT, 4, 10);
    check(s.submit_in(1, &i, KILN_WORLD_CLIENT, 3, &body, &done, &none, &h, &why) == KILN_ERR_UNAVAILABLE &&
              why == KILN_TASK_REFUSAL_NO_WORLD,
          "a session that is not the live one: NO_WORLD");
    Job j;
    check(s.submit_in(1, &i, KILN_WORLD_CLIENT, 4, &body, &done, &j, &h, &why) == KILN_OK, "bound to client session 4");
    s.post_edge(KILN_WORLD_SERVER, 1, 11);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    check(j.body_runs.load() == 0, "a server Post edge does not wake a client AFTER_STEP task");
    s.post_edge(KILN_WORLD_CLIENT, 4, 11);
    check(until([&] { return j.done_calls.load() == 1; }) && j.done_state.load() == KILN_TASK_COMPLETED,
          "the client world's next Post edge runs it");
    Job k;
    check(s.submit_in(1, &i, KILN_WORLD_CLIENT, 0, &body, &done, &k, &h, nullptr) == KILN_OK, "session 0: the live one");
    s.session_stopping(KILN_WORLD_SERVER, 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    check(k.done_calls.load() == 0, "the server world's STOPPING leaves it waiting");
    s.session_stopping(KILN_WORLD_CLIENT, 4);
    check(until([&] { return k.done_calls.load() == 1; }) && k.done_state.load() == KILN_TASK_CANCELLED && k.body_runs == 0,
          "its client session's STOPPING cancels it");
    s.session_started(KILN_WORLD_CLIENT, 5);
    Job q;
    q.release.open();
    check(s.submit_in(1, &plain, KILN_WORLD_CLIENT, 5, &body, &done, &q, &h, nullptr) == KILN_OK &&
              until([&] { return q.done_calls.load() == 1; }),
          "a plain task bound to the live session runs at once");
    Job r;
    check(s.submit(1, &i, &body, &done, &r, &h, &why) == KILN_ERR_UNAVAILABLE && why == KILN_TASK_REFUSAL_NO_SERVER_WORLD,
          "submit's AFTER_STEP stays the server world's: NO_SERVER_WORLD with only a client world");
}

// submit_in without AFTER_STEP: the binding holds until the body starts. A bound task still queued when its session
// ends (its STOPPING, or a new session of that world without one) is CANCELLED with its done and its body never runs;
// one that captured a session ending before it was published is cancelled at once; a running body sees cancelled().
KILN_TASKS_TEST(submit_in_plain_never_starts_after_its_session) {
    for (const int how : {0, 1, 2}) {  // 0: STOPPING; 1: a new session without a destroy event; 2: the capture window
        HostPlatform p;
        Env env;
        Pool pool(config(), &p);
        Service s(pool, env);
        s.session_started(KILN_WORLD_SERVER, 1);
        s.session_started(KILN_WORLD_CLIENT, 5);
        KilnTaskInfo plain = after_step("bound");
        plain.flags = 0;
        Job busy1, busy2, bound, server;
        busy1.block = busy2.block = true;
        KilnHandle h = 0;
        if (how == 2) {
            s.set_test_hook([&](Service::Point at) {
                if (at != Service::Point::AfterCapture) return;
                s.session_stopping(KILN_WORLD_CLIENT, 5);
                s.session_started(KILN_WORLD_CLIENT, 6);
            });
            check(s.submit_in(1, &plain, KILN_WORLD_CLIENT, 0, &body, &done, &bound, &h, nullptr) == KILN_OK,
                  "accepted for session 5");
            s.set_test_hook(nullptr);
        } else {
            // the owner's two slots taken: the bound task stays queued
            check(s.submit_in(1, &plain, KILN_WORLD_CLIENT, 5, &body, &done, &busy1, &h, nullptr) == KILN_OK &&
                      s.submit_in(1, &plain, KILN_WORLD_CLIENT, 5, &body, &done, &busy2, &h, nullptr) == KILN_OK &&
                      until([&] { return busy1.body_runs.load() == 1 && busy2.body_runs.load() == 1; }),
                  "two bound bodies running");
            KilnHandle hb = 0;
            check(s.submit_in(1, &plain, KILN_WORLD_CLIENT, 5, &body, &done, &bound, &hb, nullptr) == KILN_OK &&
                      s.submit_in(1, &plain, KILN_WORLD_SERVER, 1, &body, &done, &server, &h, nullptr) == KILN_OK,
                  "a client-bound and a server-bound task queued behind them");
            if (how == 0) s.session_stopping(KILN_WORLD_CLIENT, 5);
            else s.session_started(KILN_WORLD_CLIENT, 6);
            uint32_t state = 0;
            check(s.status(1, hb, &state) == KILN_OK && state == KILN_TASK_CANCELLED,
                  "the queued client-bound task is cancelled at its session's end, before its body starts");
            busy1.release.open();
            busy2.release.open();
            check(until([&] { return busy1.done_calls.load() == 1 && busy2.done_calls.load() == 1; }) &&
                      busy1.saw_cancel.load() == 1 && busy2.saw_cancel.load() == 1,
                  "the running client-bound bodies saw cancelled()");
            check(until([&] { return server.done_calls.load() == 1; }) && server.done_state.load() == KILN_TASK_COMPLETED &&
                      server.saw_cancel.load() == 0,
                  "the server-bound task is untouched by the client world's end");
        }
        check(until([&] { return bound.done_calls.load() == 1; }) && bound.done_state.load() == KILN_TASK_CANCELLED &&
                  bound.body_runs.load() == 0,
              how == 2 ? "its session ended inside the capture window: cancelled at once, never run in session 6"
                       : "never started after its session ended");
    }
}

// ---- 0.2.0-dev.32.17 (player report: both worlds' Post froze for 2.1 s while the watchdog's first report was made) ----
// A tick thread's Post edge never waits for a lock another thread holds for long. The "tick" posts from a thread of its
// own and must be back within the bound while the other thread still holds what it holds.

constexpr int kEdgeBoundMs = 1000;  // generous for sanitizers; the holder below holds until the test lets go

// Runs one Post edge on a thread of its own: true when it returned within kEdgeBoundMs (the thread is joined either way,
// after `release` lets the holder go, so a blocked edge cannot outlive the test).
template <class Release>
bool edge_returns_promptly(Service& s, uint32_t session, uint64_t step, Release release) {
    std::atomic<bool> returned{false};
    std::thread tick([&] {
        s.post_edge(session, step);
        returned.store(true);
    });
    const bool prompt = until([&] { return returned.load(); }, kEdgeBoundMs);
    release();
    tick.join();
    return prompt;
}

// A platform whose clock read stalls once on the maintenance thread (its watchdog sweep reads the clock under the pool
// mutex): a sweep slowed down while it holds the pool's lock, as cold pages on a slow drive did in the report.
class StallPlatform : public HostPlatform {
public:
    uint64_t now_ns() override {
        if (stall_maintenance.load() && description(current_thread_id()) == "kiln-task-maint" &&
            stall_maintenance.exchange(false)) {
            stalled.store(true);
            gate.wait();
        }
        return HostPlatform::now_ns();
    }
    std::atomic<bool> stall_maintenance{false}, stalled{false};
    Gate gate;
};

KILN_TASKS_TEST(edge_never_waits_for_a_stalled_sweep) {
    StallPlatform p;
    Env env;
    PoolConfig c = config();
    c.watchdog_interval_ns = 1000 * 1000;  // 1 ms
    Pool pool(c, &p);
    Service s(pool, env);
    s.session_started(1);
    check(s.post_edge(1, 1), "edge 1");
    const KilnTaskInfo i = after_step("after the stalled sweep");
    Job j;
    KilnHandle h = 0;
    check(s.submit(1, &i, &body, &done, &j, &h, nullptr) == KILN_OK, "AFTER_STEP accepted (waits for edge 2)");
    p.stall_maintenance.store(true);
    pool.set_watch_sink(+[](const Watch&, void*) {}, nullptr);
    check(until([&] { return p.stalled.load(); }), "the maintenance thread's sweep stalls holding the pool mutex");
    std::size_t waiting = 99;
    const bool prompt = edge_returns_promptly(s, 1, 2, [&] {
        waiting = pool.counts().waiting;  // the model is free: the edge was applied there
        p.gate.open();
    });
    check(prompt, "the Post edge returned while the sweep held the pool mutex (it never waits for it)");
    check(waiting == 0, "the edge released the AFTER_STEP task at once (the model's mutex was free)");
    check(until([&] { return j.done_calls.load() == 1; }) && j.done_state.load() == KILN_TASK_COMPLETED,
          "after the sweep the owed wake runs the released task, with no later edge");
    pool.set_watch_sink(nullptr, nullptr);
}

// A failed try-wake must reach idle workers even when maintenance is stuck in its sink.
KILN_TASKS_TEST(edge_wakes_without_maintenance_progress) {
    StallPlatform p;
    Env env;
    PoolConfig c = config();
    c.watchdog_interval_ns = 1000 * 1000;
    c.queued_watchdog_ns = 1000;
    Pool pool(c, &p);
    Service s(pool, env);
    s.session_started(1);
    s.post_edge(1, 1);
    Job j;
    KilnHandle h = 0;
    const auto i = after_step("no maintenance wake");
    check(s.submit(1, &i, &body, &done, &j, &h, nullptr) == KILN_OK, "waiting for edge 2");
    std::this_thread::sleep_for(std::chrono::milliseconds(30)); // workers have consumed submit's wake
    p.advance(5000);
    Gate sink_release;
    std::atomic<bool> in_sink{false};
    struct Sink { Gate* release; std::atomic<bool>* entered; } sink{&sink_release, &in_sink};
    p.stall_maintenance = true;
    pool.set_watch_sink(+[](const Watch&, void* u) {
        auto& s = *static_cast<Sink*>(u);
        *s.entered = true;
        s.release->wait();
    }, &sink);
    check(until([&] { return p.stalled.load(); }), "maintenance holds the pool mutex");
    s.post_edge(1, 2); // cannot take that mutex
    p.gate.open();
    const bool completed = until([&] { return j.done_calls.load() == 1; }, kEdgeBoundMs);
    sink_release.open();
    pool.set_watch_sink(nullptr, nullptr);
    check(completed, "idle workers receive the edge without maintenance returning from its callback");
    check(until([&] { return j.done_calls.load() == 1; }), "cleanup completed");
}

KILN_TASKS_TEST(watchdog_rechecks_a_cancelled_candidate) {
    HostPlatform p;
    Env env;
    auto c = config();
    c.queued_watchdog_ns = 1000;
    Pool pool(c, &p);
    Service s(pool, env);
    s.session_started(1);
    s.post_edge(1, 1);
    struct Cancelled : Job { Gate entered, release_done; } j;
    KilnHandle h = 0;
    const auto i = after_step("cancel between watchdog phases");
    check(s.submit(1, &i, &body, +[](KilnHandle task, uint32_t state, void* u) {
        auto& j = *static_cast<Cancelled*>(u);
        j.entered.open();
        j.release_done.wait();
        done(task, state, &j);
    }, &j, &h, nullptr) == KILN_OK, "queued candidate");
    p.advance(5000);
    // Keep terminal metadata alive in its done, so neither pointer identity nor m.running detects the cancellation.
    pool.set_test_hook([&](Pool::Point at) {
        if (at != Pool::Point::WatchStatesRead) return;
        uint32_t state = 0;
        s.cancel(1, h, &state);
        j.entered.wait();
    });
    std::vector<Watch> reports;
    pool.run_watchdog(+[](const Watch& w, void* u) { static_cast<std::vector<Watch>*>(u)->push_back(w); }, &reports);
    pool.set_test_hook(nullptr);
    check(reports.empty(), "a candidate cancelled after the model read is not reported as queued");
    j.release_done.open();
    check(until([&] { return j.done_calls.load() == 1; }), "cancelled task completes");
}

KILN_TASKS_TEST(edge_never_waits_for_the_stats_writer) {
    HostPlatform p;
    Env env;
    PoolConfig c = config();
    c.running_watchdog_ns = 1000;
    Pool pool(c, &p);
    Service s(pool, env);
    s.session_started(1);
    check(s.post_edge(1, 1), "edge 1");
    Job stuck;
    stuck.block = true;
    KilnTaskInfo plain = after_step("runs long");
    plain.flags = 0;
    KilnHandle hs = 0;
    check(s.submit(1, &plain, &body, &done, &stuck, &hs, nullptr) == KILN_OK && until([&] { return stuck.body_runs.load() == 1; }),
          "owner 1's task runs (stats slot 0)");
    const KilnTaskInfo i = after_step("owner 2 after the edge");
    Job k;
    KilnHandle hk = 0;
    check(s.submit(2, &i, &body, &done, &k, &hk, nullptr) == KILN_OK, "owner 2's AFTER_STEP task waits for edge 2");
    p.advance(5000);  // owner 1's task is over its running age: the sweep reports it
    check(pool.stats_store().try_hold_writer_for_test(0), "owner 1's stats writer flag held (a wedged writer)");
    std::vector<Watch> reports;
    std::thread sweeper([&] {
        pool.run_watchdog(+[](const Watch& w, void* user) { static_cast<std::vector<Watch>*>(user)->push_back(w); }, &reports);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));  // the sweep reaches the held flag and waits there
    bool ran_meanwhile = false;
    const bool prompt = edge_returns_promptly(s, 1, 2, [&] {
        ran_meanwhile = until([&] { return k.done_calls.load() == 1; }, kEdgeBoundMs);
        pool.stats_store().release_writer_for_test(0);
    });
    sweeper.join();
    check(prompt, "the Post edge returned while the sweep waited for the stats writer flag");
    check(ran_meanwhile, "the edge's task ran while the sweep still waited (the sweep held no pool lock)");
    check(reports.size() == 1 && reports[0].kind == Watch::Kind::RunningTooLong && reports[0].task == hs &&
              reports[0].name == "runs long" && reports[0].owner_name == "mod.1",
          "the sweep still reports the long task once, with its name and owner, after the flag came free");
    stuck.release.open();
    check(until([&] { return stuck.done_calls.load() == 1; }), "the long task ends");
}

KILN_TASKS_TEST(edge_never_waits_for_a_held_model) {
    HostPlatform p;
    Env env;
    Pool pool(config(), &p);
    Service s(pool, env);
    s.session_started(1);
    check(s.post_edge(1, 1), "edge 1");
    const KilnTaskInfo i = after_step("released while the model was held");
    Job j;
    KilnHandle h = 0;
    check(s.submit(1, &i, &body, &done, &j, &h, nullptr) == KILN_OK, "AFTER_STEP accepted (waits for edge 2)");
    // a submit that stops inside the model's publication: it holds the model mutex and the pool mutex together
    std::atomic<bool> hold{true}, held{false};
    Gate let_go;
    pool.set_model_test_hook([&](Model::Point at) {
        if (at != Model::Point::SubmitPublishing || !hold.exchange(false)) return;
        held.store(true);
        let_go.wait();
    });
    KilnTaskInfo plain = i;
    plain.flags = 0;
    Job other;
    std::thread submitter([&] {
        KilnHandle ho = 0;
        check(s.submit(2, &plain, &body, &done, &other, &ho, nullptr) == KILN_OK, "the held submit is accepted after all");
    });
    check(until([&] { return held.load(); }), "a submit holds the model and pool mutexes");
    const bool prompt = edge_returns_promptly(s, 1, 2, [&] { let_go.open(); });
    submitter.join();
    pool.set_model_test_hook(nullptr);
    check(prompt, "the Post edge returned while another thread held the model and pool mutexes");
    check(until([&] { return j.done_calls.load() == 1; }) && j.done_state.load() == KILN_TASK_COMPLETED,
          "the published edge was applied by the model's next holder and its task ran");
    check(until([&] { return other.done_calls.load() == 1; }), "the held submit's task ran too");
    check(s.post_edge(1, 3) && pool.counts().waiting == 0, "later edges go on as before");
}

// Edges published while the model is held keep their order: two edges of one session keep the later; a STOPPING (through
// the model) applies a published edge before it ends the session, so a task that edge released runs instead of being
// cancelled.
KILN_TASKS_TEST(published_edges_keep_their_order) {
    Model m;
    check(m.open_owner(1, "a") == KILN_OK, "owner");
    std::vector<KilnHandle> waits;
    for (uint64_t captured : {1ull, 2ull, 3ull}) {
        SubmitArgs a;
        a.name = "waits";
        a.after_step = true;
        a.world = KILN_WORLD_SERVER;
        a.session = 7;
        a.edge = captured;
        a.payload.body = a.payload.done = 1;
        KilnHandle h = 0;
        Refusal why = Refusal::None;
        check(m.submit(1, a, &h, &why) == KILN_OK, "AFTER_STEP accepted");
        waits.push_back(h);
    }
    check(m.counts().waiting == 3, "three wait for edges of session 7");
    // hold the model's mutex from another thread (a submit stopped inside its publication)
    std::atomic<bool> hold{true}, held{false};
    Gate let_go;
    m.set_test_hook([&](Model::Point at) {
        if (at != Model::Point::SubmitPublishing || !hold.exchange(false)) return;
        held.store(true);
        let_go.wait();
    });
    std::thread holder([&] {
        SubmitArgs a;
        a.name = "holder";
        a.payload.body = a.payload.done = 1;
        KilnHandle h = 0;
        Refusal why = Refusal::None;
        m.submit(1, a, &h, &why);
    });
    check(until([&] { return held.load(); }), "the model's mutex is held");
    check(!m.post_edge(KILN_WORLD_SERVER, 7, 3) && !m.post_edge(KILN_WORLD_SERVER, 7, 2),
          "edges 3 and 2 of session 7 are published, not applied (the mutex is held)");
    check(m.post_edge(KILN_WORLD_SERVER, 6, 99), "an older session's edge changes nothing");
    let_go.open();
    holder.join();
    m.set_test_hook(nullptr);
    m.end_session(KILN_WORLD_SERVER, 7);  // through the mutex: the published edge 3 first, then the end
    uint32_t ready = 0, cancelled = 0;
    for (KilnHandle h : waits) {
        State st = State::None;
        m.status(1, h, &st);
        ready += st == State::Queued;
        cancelled += st == State::Cancelled;
    }
    check(ready == 2 && cancelled == 1,
          "edge 3 (the later of the two) released the tasks captured at 1 and 2 before the end cancelled the one at 3");
}
// Both single-entry slots are overwritten many times while a reader drains them. A later edge covers every
// earlier edge in that same session; no task may run twice, move worlds, or survive its owner's drain.
KILN_TASKS_TEST(published_edges_two_world_stress) {
    for (uint32_t round = 1; round <= 30; ++round) {
        Model m;
        check(m.open_owner(1, "stress") == KILN_OK, "stress owner");
        for (uint32_t world : {KILN_WORLD_SERVER, KILN_WORLD_CLIENT}) {
            for (uint64_t edge = 0; edge < 40; ++edge) {
                SubmitArgs a;
                a.name = "waiting";
                a.after_step = true;
                a.world = world;
                a.session = round;
                a.edge = edge;
                KilnHandle h = 0;
                check(m.submit(1, a, &h, nullptr) == KILN_OK, "stress wait accepted");
            }
        }
        kiln::tasks::test::StartLine start(3);
        auto post = [&](uint32_t world) {
            start.arrive();
            for (uint64_t edge = 1; edge <= 40; ++edge) m.post_edge(world, round, edge);
        };
        std::thread server(post, KILN_WORLD_SERVER), client(post, KILN_WORLD_CLIENT);
        start.arrive();
        uint32_t bodies = 0, dones = 0;
        std::unordered_set<KilnHandle> seen;
        while (dones < 80) {
            Work w;
            if (!m.dequeue(Slot::Normal, &w)) { std::this_thread::yield(); continue; }
            if (w.kind == Work::Kind::Body) {
                check(seen.insert(w.task).second, "each released body runs exactly once");
                ++bodies;
                m.segment_ended(w, false, Outcome::Completed);
            } else {
                ++dones;
                m.done_returned(w);
            }
        }
        server.join();
        client.join();
        uint32_t left = 99;
        m.seal(1, &left);
        check(bodies == 80 && left == 0 && m.counts().waiting == 0, "both slots drain without lost or duplicate edges");
    }
}

}  // namespace

int main(int argc, char** argv) { return kiln::tasks::test::run(argc, argv, "tasks edges"); }
