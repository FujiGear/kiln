// SPDX-License-Identifier: MIT
#pragma once
#include <atomic>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include "pins_diff.h"

namespace kmk::pins {
// Game access runs only on the client main thread (Post observation, Pre queued writes/validation).
// Production supplies SEH-guarded reads/calls; host tests supply a fake list. Type membership reads a copied resource.
struct Access {
    void* user = nullptr;
    bool (*registry)(void*, uintptr_t*) = nullptr;
    bool (*generation)(void*, uintptr_t, uint32_t*) = nullptr;
    bool (*header)(void*, uintptr_t, Header*) = nullptr;
    bool (*node)(void*, uintptr_t, Node*) = nullptr;
    bool (*create)(void*, uintptr_t, const KilnPin*, uint32_t*) = nullptr;
    bool (*remove)(void*, uintptr_t, uint32_t) = nullptr;
    bool (*pool)(void*, uintptr_t, Pool*) = nullptr;
    bool (*bitmap)(void*, uintptr_t, uint64_t*) = nullptr;
    int (*type)(void*, uint32_t) = nullptr;  // -1: metadata unreachable, 0: absent, 1: present
};
struct Owners { void* user = nullptr; bool (*alive)(void*, KilnOwner) = nullptr; };
class Watch {
public:
    Watch(bool client, bool sites, bool events, Access access, Owners owners, const char* reason = nullptr);
    KilnResult status(KilnPinsStatus* out);
    KilnResult snapshot(KilnPin* out, uint32_t cap, uint32_t* count);
    KilnResult subscribe(KilnOwner owner, KilnPinEventFn fn, void* user, KilnHandle* out);
    KilnResult unsubscribe(KilnHandle handle);
    KilnResult create(KilnOwner, const KilnPin*, KilnPinDoneFn, void*, uint64_t* ticket);
    KilnResult remove(KilnOwner, uint64_t, KilnPinDoneFn, void*, uint64_t* ticket);
    void poll(uint64_t session);  // one completed client tick; publishes before calling any subscriber
    void lost(const char* why);  // invalidate immediately; RESET is delivered at the next client Post
    void owner_gone(KilnOwner owner);  // retirement observer: no waiting, no callback or game call
    void events_enabled(bool enabled);
    void writes_enabled(bool enabled);
    void drain(uint64_t session);  // at most 16 operations from the admission batch; completions run at Pre
private:
    struct Op {
        KilnOwner owner = 0; uint64_t ticket = 0; uint32_t epoch = 0; uintptr_t registry = 0;
        bool creating = false, cancelled = false;
        uint32_t slot = 0;
        KilnPin pin{}; KilnPinDoneFn done = nullptr; void* user = nullptr;
    };
    KilnResult enqueue(KilnOwner owner, const KilnPin* spec, uint64_t id, KilnPinDoneFn done, void* user, uint64_t* ticket);
    KilnPinResult execute(const Op& op, uint64_t session);
    void sample_locked(uint64_t session);
    struct Sub {
        KilnHandle id = 0; KilnOwner owner = 0; KilnPinEventFn fn = nullptr; void* user = nullptr;
        uint64_t after = 0;
        std::atomic<bool> retired{false}; std::atomic<uint32_t> active{0};
    };
    void lost_locked(const char* why);
    void deliver(const std::vector<KilnPinEvent>& batch);
    bool alive(KilnOwner owner) const;
    bool client_, sites_, events_, ready_ = false;
    Access access_;
    Owners owners_;
    std::string reason_;
    std::mutex mu_;  // published snapshot and subscription list; never held across a consumer callback
    Diff diff_;
    uintptr_t registry_ = 0;
    uint64_t session_ = 0;
    uint32_t generation_ = 0;
    std::vector<KilnPinEvent> pending_;
    std::vector<std::shared_ptr<Sub>> subs_;
    KilnHandle next_ = 0;
    bool writes_ = false;
    uint64_t next_ticket_ = 0;
    std::deque<Op> queue_;
};
}  // namespace kmk::pins

namespace kmk {
void pins_start(bool pre);
void pins_pre();
using PinTypeRead = bool (*)(const uint8_t[16], uint32_t, size_t, std::vector<uint8_t>*, void*);
void pins_types(PinTypeRead read, void* user);
void pins_ready();
void pins_world(const KilnWorldEvent& event);
void pins_post();
extern const KilnPinsApi kPinsTable;
}  // namespace kmk
