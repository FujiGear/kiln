// SPDX-License-Identifier: MIT
// gate: binder creatureState (owner-scoped callbacks for the qualified inline
// hit seam)
#pragma once
#include "services/kiln_combat.h"
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <unordered_set>
#include <vector>
namespace kc::inlinehit {
inline thread_local bool inside = false;
template <class Facts, class Change, class Function> class Subscriptions {
    struct Entry {
        KilnOwner owner = 0;
        KilnHandle handle = 0;
        Function fn = nullptr;
        void *user = nullptr;
        std::atomic<bool> active{true};
        std::atomic<uint32_t> inflight{0};
        std::mutex mu;
        std::condition_variable quiet;
        bool enter() {
            inflight.fetch_add(1);
            if (active.load())
                return true;
            leave();
            return false;
        }
        void leave() {
            if (inflight.fetch_sub(1) == 1) {
                std::lock_guard lock(mu);
                quiet.notify_all();
            }
        }
        void drain() {
            std::unique_lock lock(mu);
            quiet.wait(lock, [&] { return inflight.load() == 0; });
        }
    };
    using List = std::vector<std::shared_ptr<Entry>>;
    std::atomic<std::shared_ptr<const List>> list_{std::make_shared<List>()};
    std::mutex writers_;
    std::unordered_set<KilnOwner> retired_;
    KilnHandle next_ = 1;

  public:
    KilnResult add(KilnOwner owner, Function fn, void *user, KilnHandle *out) {
        if (out)
            *out = 0;
        if (!owner || !fn || !out)
            return KILN_ERR_INVALID_ARGUMENT;
        if (inside)
            return KILN_ERR_WRONG_THREAD;
        std::lock_guard lock(writers_);
        if (retired_.contains(owner))
            return KILN_ERR_REVOKED;
        if (!next_)
            return KILN_ERR_UNAVAILABLE;
        auto entry = std::make_shared<Entry>();
        entry->owner = owner;
        entry->handle = next_++;
        entry->fn = fn;
        entry->user = user;
        auto next = std::make_shared<List>(*list_.load());
        next->push_back(entry);
        list_.store(next);
        *out = entry->handle;
        return KILN_OK;
    }
    KilnResult remove(KilnOwner owner, KilnHandle handle) {
        if (inside)
            return KILN_ERR_WRONG_THREAD;
        std::shared_ptr<Entry> removed;
        {
            std::lock_guard lock(writers_);
            auto next = std::make_shared<List>();
            for (const auto &e : *list_.load()) {
                if (e->owner == owner && e->handle == handle) {
                    e->active = false;
                    removed = e;
                } else
                    next->push_back(e);
            }
            if (!removed)
                return KILN_ERR_NOT_FOUND;
            list_.store(next);
        }
        removed->drain();
        return KILN_OK;
    }
    KilnResult retire(KilnOwner owner) {
        if (inside)
            return KILN_ERR_WRONG_THREAD;
        List removed;
        {
            std::lock_guard lock(writers_);
            retired_.insert(owner);
            auto next = std::make_shared<List>();
            for (const auto &e : *list_.load()) {
                if (e->owner == owner) {
                    e->active = false;
                    removed.push_back(e);
                } else
                    next->push_back(e);
            }
            list_.store(next);
        }
        for (const auto &e : removed)
            e->drain();
        return KILN_OK;
    }
    KilnResult close() {
        if (inside)
            return KILN_ERR_WRONG_THREAD;
        std::shared_ptr<const List> removed;
        {
            std::lock_guard lock(writers_);
            removed = list_.load();
            for (const auto &e : *removed)
                e->active = false;
            list_.store(std::make_shared<List>());
        }
        for (const auto &e : *removed)
            e->drain();
        return KILN_OK;
    }
    bool any() const {
        for (const auto &e : *list_.load())
            if (e->active.load())
                return true;
        return false;
    }
    template <class Guard> void run(const Facts &facts, Change &change, Guard guard) {
        const auto snapshot = list_.load();
        struct Restore {
            bool previous;
            ~Restore() { inside = previous; }
        } restore{inside};
        inside = true;
        for (const auto &e : *snapshot) {
            if (!e->enter())
                continue;
            const auto before = change;
            if (!guard(e->fn, &facts, &change, e->user)) {
                change = before;
                e->active = false;
            }
            change.size = sizeof change;
            e->leave();
        }
    }
};
using Callbacks = Subscriptions<KilnInlineHit, KilnInlineHitChange, KilnInlineHitFn>;
// EMF's MIT once-per-propagation-chain policy: don't spend the callback on a
// non-handling weakspot.
class Once {
    const void *hit_ = nullptr;
    uint32_t impact_ = 0, last_ = 0;
    bool fired_ = false, propagate_ = false;

  public:
    bool should_fire(const void *hit, uint32_t impact, uint32_t target, uint32_t from, bool applies) {
        const bool parent = propagate_ && hit == hit_ && impact == impact_ && from && from == last_;
        propagate_ = false;
        if (!parent) {
            hit_ = hit;
            impact_ = impact;
            fired_ = false;
        }
        last_ = target;
        if (!applies || fired_)
            return false;
        fired_ = true;
        return true;
    }
    void note(bool propagate) { propagate_ = propagate; }
    void reset() { *this = Once{}; }
};
using TemplateFn = const void *(KILN_CALL *)(uintptr_t, uint32_t, uint32_t);
inline TemplateFn get_template = nullptr;
const void *template_component(uintptr_t world, uint32_t entity);
bool guarded(KilnInlineHitFn, const KilnInlineHit *, KilnInlineHitChange *, void *);
} // namespace kc::inlinehit
