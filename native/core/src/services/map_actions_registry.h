// SPDX-License-Identifier: MIT
#pragma once
#include "services/kiln_map_actions.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
namespace kiln::map_actions {
inline bool id_ok(KilnStr id) {
    if (!id.ptr || !id.len || id.len > 48) return false;
    for (size_t i = 0; i < id.len; ++i) {
        const char c = id.ptr[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
              c == '_' || c == '.' || c == '-' || c == ':')) return false;
    }
    return true;
}
inline KilnStr str(const std::string& s) { return {s.data(), s.size()}; }
struct Entry {
    KilnOwner owner;
    std::string owner_id, id, name;
    uint32_t hold;
    KilnMapActionFn fn;
    void* user;
    std::atomic<bool> live{true};
};
class Registry {
    std::mutex mu_;
    std::vector<std::shared_ptr<Entry>> entries_;
    uint64_t revision_ = 1;
public:
    KilnResult set(KilnOwner owner, std::string owner_id, const KilnMapActionSpec* s, KilnMapActionFn fn, void* user) {
        if (!owner || !s || s->size < sizeof *s || !id_ok(s->id) || !fn ||
            (!s->display_name.ptr && s->display_name.len)) return KILN_ERR_INVALID_ARGUMENT;
        auto e = std::make_shared<Entry>();
        e->owner = owner; e->owner_id = std::move(owner_id); e->id.assign(s->id.ptr, s->id.len);
        e->name = s->display_name.len ? std::string(s->display_name.ptr, s->display_name.len) : e->id;
        e->hold = s->hold_ms; e->fn = fn; e->user = user;
        std::lock_guard lock(mu_);
        for (auto& old : entries_) if (old->owner == owner && old->id == e->id) {
            old->live = false; old = std::move(e); ++revision_; return KILN_OK;
        }
        entries_.push_back(std::move(e)); ++revision_; return KILN_OK;
    }
    KilnResult remove(KilnOwner owner, KilnStr id) {
        if (!owner || !id_ok(id)) return KILN_ERR_INVALID_ARGUMENT;
        std::lock_guard lock(mu_);
        auto i = std::find_if(entries_.begin(), entries_.end(), [&](auto& e) {
            return e->owner == owner && e->id == std::string_view(id.ptr, id.len);
        });
        if (i == entries_.end()) return KILN_ERR_NOT_FOUND;
        (*i)->live = false; entries_.erase(i); ++revision_; return KILN_OK;
    }
    void retire(KilnOwner owner) {
        std::lock_guard lock(mu_);
        const auto n = std::erase_if(entries_, [&](auto& e) { if (e->owner != owner) return false; e->live = false; return true; });
        if (n) ++revision_;
    }
    std::vector<std::shared_ptr<Entry>> snapshot(uint64_t* revision) {
        std::lock_guard lock(mu_); *revision = revision_; return entries_;
    }
    std::shared_ptr<Entry> find(KilnOwner owner, KilnStr id) {
        uint64_t rev;
        for (auto& e : snapshot(&rev)) if (e->live && e->owner == owner && e->id == std::string_view(id.ptr, id.len)) return e;
        return {};
    }
    void fault(const std::shared_ptr<Entry>& entry) {
        std::lock_guard lock(mu_);
        if (entry->live.exchange(false)) { std::erase(entries_, entry); ++revision_; }
    }
};
}
