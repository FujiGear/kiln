// SPDX-License-Identifier: MIT
// kiln.net's guard on a Kiln client's create path, its bookkeeping (sigdb net.client_guard; docs/re/network.md "The guard
// on a Kiln client"): which creates of this connection were dropped, by Kiln at the reader's template call or by the game
// on its own branch for a template it lacks, so that their children are dropped too, and which templates this game lacks
// (each told once per connection). Portable: net.cpp's hooks read the reader's frame and call it on the thread that reads
// the server's messages; the client's connection reset comes from another hook. tests/create_guard_test.cpp runs it on the
// host.
#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <set>

namespace knet {

using TemplateGuid = std::array<uint8_t, 16>;

class CreateGuard {
public:
    // Nothing was dropped on this connection: a create whose template was found goes on after this one test.
    bool quiet() const { return !any_.load(std::memory_order_relaxed); }

    // At the reader's template call (net/CreateTemplateCall). `found`: the reader has the template (a reader with its own
    // branch for a miss always has, there). `guid`: the create's template, null where this build does not say where it
    // is. True: drop the create here (its template is missing, or its parent was dropped on this connection). A create
    // that goes on clears its id from the dropped ones (should the server give a destroyed entity's id to a new one).
    // *first is set when this is the first create of a missing template on this connection (the caller tells it).
    bool at_call(bool found, uint32_t entity, uint32_t parent, const TemplateGuid* guid, bool* first);

    // The game dropped a create of a template it lacks on its own branch (net/CreateTemplateMiss, readers since client
    // 27054636): remembered, so that its children are dropped at the call. *first as for at_call.
    void game_dropped(uint32_t entity, const TemplateGuid* guid, bool* first);

    void reset();                      // a new connection: nothing dropped, nothing missing (the total stays)
    size_t missing_templates() const;  // templates this game lacks, seen on this connection (one an unnamed one)
    uint64_t dropped_total() const { return total_.load(std::memory_order_relaxed); }  // the game's and Kiln's, children included

private:
    bool note_missing_locked(const TemplateGuid* guid);  // true for the template's first drop on this connection
    void dropped_locked(uint32_t entity);

    mutable std::mutex mu_;
    std::set<uint32_t> dropped_;                // entities whose last create was dropped on this connection
    std::map<TemplateGuid, uint64_t> missing_;  // templates this game lacks, creates dropped for each
    std::atomic<bool> any_{false};              // read on every create
    std::atomic<uint64_t> total_{0};
};

}  // namespace knet
