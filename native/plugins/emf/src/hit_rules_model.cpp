// SPDX-License-Identifier: MIT
// Entity-hit policy ported from EMF's src/core/hits.cpp (MIT); game facts are
// supplied by kiln.combat.
#include "hit_rules_model.h"
#include <algorithm>
#include <climits>
#include <cmath>
#include <mutex>
namespace kemf::hits {
namespace {
bool special(uint32_t who) { return who == EMF_HIT_PLAYERS || who == EMF_HIT_CREATURES || who == EMF_HIT_OBJECTS; }
bool side(uint32_t want, uint32_t entity, uint32_t part, uint8_t cls) {
    if (!want)
        return true;
    if (special(want))
        return entity && cls == static_cast<uint8_t>(want - EMF_HIT_PLAYERS + 1);
    return want == entity || (part && want == part);
}
int32_t clamp(int64_t v) { return static_cast<int32_t>(std::clamp<int64_t>(v, INT32_MIN, INT32_MAX)); }
} // namespace
bool rule_valid(const EmfHitRule &r, std::string *why) {
    auto no = [&](const char *text) {
        if (why)
            *why = text;
        return false;
    };
    if (r.size < 36)
        return no("its size is smaller than EmfHitRule (set size = sizeof(EmfHitRule))");
    if (r.attacker >= 0xfffffff0u && !special(r.attacker))
        return no("attacker is not 0, an entity or EMF_HIT_PLAYERS / _CREATURES / "
                  "_OBJECTS");
    if (r.target >= 0xfffffff0u && !special(r.target))
        return no("target is not 0, an entity or EMF_HIT_PLAYERS / _CREATURES / "
                  "_OBJECTS");
    if (!std::isfinite(r.scale) || r.scale < 0 || r.scale > 100)
        return no("scale must be between 0 and 100");
    if (r.add < -1000000 || r.add > 1000000)
        return no("add must be between -1000000 and 1000000");
    if (r.min_health < 0)
        return no("min_health must be 0 or more");
    if (r.healing && r.min_health > 0)
        return no("min_health does nothing on healing hits");
    if (r.kinds & ~EMF_HIT_KINDS_ALL)
        return no("kinds has a bit for no kind (EMF_HIT_KINDS_ALL is 0x1F)");
    if (!r.cancel && r.scale == 1 && !r.add && !r.min_health)
        return no("it does nothing (no cancel, scale 1, add 0, min_health 0)");
    return true;
}
bool rule_matches(const EmfHitRule &r, const EmfHit &h, uint8_t attacker_class, uint8_t target_class) {
    const auto kinds = r.kinds ? r.kinds : 1u;
    if (h.kind > EMF_HIT_KIND_DROWNING || !(kinds & (1u << h.kind)))
        return false;
    const bool heal = (h.flags & EMF_HIT_HEALING) || h.amount < 0;
    return (r.healing != 0) == heal && side(r.attacker, h.attacker, 0, attacker_class) &&
           side(r.target, h.target, h.part, target_class) && (h.flags & r.flags_all) == r.flags_all &&
           (!r.damage_types_any || (h.damage_types & r.damage_types_any)) && (!r.attacks || (h.attacks & r.attacks));
}
uint32_t Rules::add(const EmfHitRule &r, std::string *why, bool reserved) {
    if (!rule_valid(r, why))
        return 0;
    std::unique_lock lock(mutex_);
    if (rules_.size() >= 64) {
        if (why)
            *why = "there are already 64 rules";
        return 0;
    }
    if (!next_) {
        if (why)
            *why = "rule id space exhausted";
        return 0;
    }
    auto copy = r;
    copy.size = sizeof copy;
    const auto id = next_++;
    rules_.push_back({id, copy, reserved});
    return id;
}
bool Rules::remove(uint32_t id) {
    std::unique_lock lock(mutex_);
    const auto it = std::find_if(rules_.begin(), rules_.end(), [&](const Entry &r) { return !r.reserved && r.id == id; });
    if (it == rules_.end())
        return false;
    rules_.erase(it);
    return true;
}
void Rules::finish_order(uint32_t drop, uint32_t publish) {
    std::unique_lock lock(mutex_);
    for (auto it = rules_.begin(); it != rules_.end();) {
        // Publish in place: EMF composes rules in ID order, including user rules added during admission.
        if (it->id == publish) it->reserved = false;
        if (it->id == drop) it = rules_.erase(it);
        else ++it;
    }
}
size_t Rules::size() const {
    std::shared_lock lock(mutex_);
    return rules_.size();
}
void Rules::apply(EmfHit &h, uint8_t attacker_class, uint8_t target_class) const {
    const bool heal = (h.flags & EMF_HIT_HEALING) || h.amount < 0;
    int32_t floor = 0;
    std::shared_lock lock(mutex_);
    for (const auto &entry : rules_) {
        const auto &r = entry.rule;
        if (entry.reserved || !rule_matches(r, h, attacker_class, target_class))
            continue;
        if (r.cancel)
            h.cancel = 1;
        const int64_t scaled = static_cast<int64_t>(std::trunc(static_cast<double>(h.amount) * r.scale));
        const auto amount = scaled + r.add;
        h.amount = clamp(heal ? std::min<int64_t>(amount, 0) : std::max<int64_t>(amount, 0));
        h.stamina =
            clamp(std::max<int64_t>(0, static_cast<int64_t>(std::trunc(static_cast<double>(h.stamina) * r.scale))));
        floor = std::max(floor, r.min_health);
    }
    if (floor > 0 && !heal && h.health_before >= 0 && h.amount > 0)
        h.amount = std::min(h.amount, std::max(0, h.health_before - floor));
    h.health_after =
        h.health_before < 0 ? -1 : clamp(std::max<int64_t>(0, static_cast<int64_t>(h.health_before) - h.amount));
}
} // namespace kemf::hits
