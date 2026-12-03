// SPDX-License-Identifier: MIT
// kiln.net's create guard bookkeeping (create_guard.h).
#include "create_guard.h"

namespace knet {

namespace {
// The key of a template this build cannot name (no GUID is all zeros in the game's tables).
constexpr TemplateGuid kUnnamed{};
}  // namespace

bool CreateGuard::note_missing_locked(const TemplateGuid* guid) {
    return ++missing_[guid ? *guid : kUnnamed] == 1;
}

void CreateGuard::dropped_locked(uint32_t entity) {
    dropped_.insert(entity);
    any_.store(true, std::memory_order_relaxed);
    total_.fetch_add(1, std::memory_order_relaxed);
}

bool CreateGuard::at_call(bool found, uint32_t entity, uint32_t parent, const TemplateGuid* guid, bool* first) {
    *first = false;
    if (found && quiet()) return false;
    std::lock_guard<std::mutex> lk(mu_);
    if (!found) {
        *first = note_missing_locked(guid);
    } else if (parent == 0 || !dropped_.count(parent)) {
        dropped_.erase(entity);  // created: a dropped entity's id the server gave again is no longer a dropped parent
        return false;            // no parent, or a child of something this game has
    }
    dropped_locked(entity);
    return true;
}

void CreateGuard::game_dropped(uint32_t entity, const TemplateGuid* guid, bool* first) {
    std::lock_guard<std::mutex> lk(mu_);
    *first = note_missing_locked(guid);
    dropped_locked(entity);
}

void CreateGuard::reset() {
    std::lock_guard<std::mutex> lk(mu_);
    dropped_.clear();
    missing_.clear();
    any_.store(false, std::memory_order_relaxed);
}

size_t CreateGuard::missing_templates() const {
    std::lock_guard<std::mutex> lk(mu_);
    return missing_.size();
}

}  // namespace knet
