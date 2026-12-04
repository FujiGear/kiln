// SPDX-License-Identifier: MIT
// kiln.client's state answer (client.cpp c_state) from tick::session's. Pure, so the host test drives it:
// native/core/tests/test-client-state.sh.
//
// tick::session refuses after a tick fault (tick.cpp disable(): "tick delivery disabled until restart") and leaves the
// caller's record empty, where side 0 reads as KILN_SIDE_SERVER. Before 0.2.0-dev.32.18 state() still answered KILN_OK
// with that record, so a game client said it was a dedicated server for the rest of the run (managed Client.IsClient
// false, Client.IsDedicatedServer true). Now a failed read answers KILN_ERR_UNAVAILABLE ("Kiln cannot tell") and still
// fills the record, for a caller that reads it without checking the result:
//  - side: this process's own side from the exe's identity (image().side, the same as KilnApi.side), never the other one;
//  - session KILN_SESSION_NONE, local_player 0, flags 0: no world, local player or world stop that Kiln sees now (the
//    shape KilnApi.session gives in safe idle);
//  - generation and the four since-boot counters: the highest values a good read gave. They never go back to 0, so a
//    caller that compares sessions sees no new world that never started.
#pragma once
#include <atomic>
#include <cstdint>

#include "services/kiln_client.h"

namespace kiln::client_state {

// The highest generation and counters good reads gave. Any thread: each field rises on its own (tick's counters only
// grow), so two threads with reads of different age never lower one.
struct Last {
    std::atomic<uint32_t> generation{0}, client_session{0}, server_session{0};
    std::atomic<uint64_t> client_steps{0}, server_steps{0};
};

// What kiln.client knows without tick::session.
struct Facts {
    uint32_t side;            // image().side: KILN_SIDE_* from the exe's identity, known also when the tick faulted
    KilnEntity local_player;  // the local player the client world's Pre read last (client.cpp g_local)
    bool local_player_known;  // sigdb client.local_player resolved on this build (client.cpp g_lpd_entity >= 0)
};

template <class T>
void keep_highest(std::atomic<T>& kept, T value) {
    T now = kept.load(std::memory_order_relaxed);
    while (value > now && !kept.compare_exchange_weak(now, value, std::memory_order_relaxed)) {
    }
}

// The answer for tick::session's result `session_rc` and record `s`. *out is always written (out->size checked by the
// caller); the result is KILN_OK for a good read and KILN_ERR_UNAVAILABLE when tick::session refused.
inline KilnResult compose(KilnResult session_rc, const KilnSessionInfo& s, const Facts& f, Last& last,
                          KilnClientState* out) {
    KilnClientState c{};
    c.size = sizeof c;
    c.side = f.side;
    if (session_rc != KILN_OK) {
        c.session = KILN_SESSION_NONE;
        c.generation = last.generation.load(std::memory_order_relaxed);
        c.client_session = last.client_session.load(std::memory_order_relaxed);
        c.server_session = last.server_session.load(std::memory_order_relaxed);
        c.client_steps = last.client_steps.load(std::memory_order_relaxed);
        c.server_steps = last.server_steps.load(std::memory_order_relaxed);
        *out = c;
        return KILN_ERR_UNAVAILABLE;
    }
    c.session = s.state;
    c.generation = s.generation;
    c.local_player = (s.state == KILN_SESSION_HOST || s.state == KILN_SESSION_REMOTE) ? f.local_player : 0;
    c.flags = (f.local_player_known ? static_cast<uint32_t>(KILN_CLIENT_LOCAL_PLAYER) : 0u) |
              (s.lifecycle ? static_cast<uint32_t>(KILN_CLIENT_LIFECYCLE) : 0u);
    c.client_session = s.sessions[KILN_WORLD_CLIENT];
    c.server_session = s.sessions[KILN_WORLD_SERVER];
    c.client_steps = s.steps[KILN_WORLD_CLIENT];
    c.server_steps = s.steps[KILN_WORLD_SERVER];
    keep_highest(last.generation, c.generation);
    keep_highest(last.client_session, c.client_session);
    keep_highest(last.server_session, c.server_session);
    keep_highest(last.client_steps, c.client_steps);
    keep_highest(last.server_steps, c.server_steps);
    *out = c;
    return KILN_OK;
}

}  // namespace kiln::client_state
