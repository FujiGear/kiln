// SPDX-License-Identifier: MIT
// gate: binder hosted (kiln-emf's inline entity-hit rules and callbacks through
// kiln.combat's copied worker facts)
#include "emf_internal.h"
#include "hit_rules_model.h"
#include <algorithm>
#include <climits>
#include <intrin.h>
#include <memory>
namespace kemf {
namespace {
hits::Rules rules;
struct Before {
    EmfHitBeforeCallback fn = nullptr;
    void *user = nullptr;
    Mod *mod = nullptr;
    std::atomic<bool> on{true};
};
std::mutex before_mutex, bind_mutex;
std::vector<std::shared_ptr<Before>> callbacks;
KilnHandle subscription = 0;
bool stopping = false;
struct Call {
    Before *entry;
    EmfWorld *world;
    EmfHit *hit;
};
void invoke(void *raw) {
    auto &c = *static_cast<Call *>(raw);
    c.entry->fn(c.world, c.hit, c.entry->user);
}
int32_t after(int32_t health, int32_t amount) {
    return health < 0 ? -1
                      : static_cast<int32_t>(std::clamp<int64_t>(static_cast<int64_t>(health) - amount, 0, INT32_MAX));
}
void KILN_CALL inline_hit(const KilnInlineHit *facts, KilnInlineHitChange *change, void *) {
    if (!facts || facts->size < sizeof *facts || !change || change->size < sizeof *change)
        return;
    auto *world = reinterpret_cast<EmfWorld *>(g_api->world(KILN_WORLD_SERVER));
    if (!world)
        return;
    EmfHit h{};
    h.size = sizeof h;
    h.attacker = facts->attacker;
    h.source = facts->source;
    h.target = facts->target;
    h.part = facts->part;
    h.amount = change->amount;
    h.stamina = change->stamina;
    h.flags = facts->flags;
    h.damage_types = facts->damage_types;
    h.attacks = facts->attacks;
    h.kind = EMF_HIT_KIND_HIT;
    h.weapon_category = facts->weapon_category;
    h.weapon_item = facts->weapon_item;
    h.program = facts->program;
    h.impact = facts->impact;
    h.reaction = change->reaction;
    h.target_faction = facts->target_faction;
    h.from_mod = facts->from_mod;
    h.health_before = facts->health_before;
    h.health_after = after(h.health_before, h.amount);
    h.cancel = change->cancel;
    h.position[0] = static_cast<float>(facts->position.x);
    h.position[1] = static_cast<float>(facts->position.y);
    h.position[2] = static_cast<float>(facts->position.z);
    rules.apply(h, facts->attacker_class, facts->target_class);
    std::vector<std::shared_ptr<Before>> snapshot;
    {
        std::lock_guard lock(before_mutex);
        snapshot = callbacks;
    }
    for (const auto &entry : snapshot) {
        if (!entry->on.load())
            continue;
        // This is an impact worker, not a tick/world-program callback. Live
        // tick-only APIs must still refuse.
        ContextScope scope(entry->mod, world, false);
        Call call{entry.get(), world, &h};
        const auto start = qpc_ns();
        if (!guarded(entry->mod, "a before-the-hit callback", &invoke, &call))
            entry->on = false;
        account(entry->mod, qpc_ns() - start);
    }
    change->amount = static_cast<int32_t>(std::clamp<int64_t>(h.amount, -INT32_MAX, INT32_MAX));
    change->stamina = static_cast<int32_t>(std::clamp<int64_t>(h.stamina, -INT32_MAX, INT32_MAX));
    if (h.reaction <= 10)
        change->reaction = h.reaction;
    change->cancel = h.cancel ? 1 : 0;
}
bool bind(const Mod *mod, const char *fn) {
    std::lock_guard lock(bind_mutex);
    if (stopping) {
        refuse(mod, fn, "the EMF host is stopping");
        return false;
    }
    if (subscription)
        return true;
    if (!S.combat ||
        S.combat->header.size < offsetof(KilnCombatApi, hit_unsubscribe) + sizeof(S.combat->hit_unsubscribe) ||
        !S.combat->hit_subscribe || !S.combat->hit_unsubscribe) {
        unsupported(mod, fn, "kiln.combat has no worker-safe inline hit subscription");
        return false;
    }
    const auto rc = S.combat->hit_subscribe(g_owner, &inline_hit, nullptr, &subscription);
    if (rc != KILN_OK || !subscription) {
        subscription = 0;
        unsupported(mod, fn, "the qualified native before-hit seam is unavailable");
        return false;
    }
    return true;
}
bool api_before(EmfHitBeforeCallback fn, void *user) {
    Mod *mod = fn ? mod_of_address(reinterpret_cast<const void *>(fn)) : nullptr;
    if (!mod)
        mod = caller_mod(_ReturnAddress());
    note_call("on_hit_before");
    if (!fn) {
        refuse(mod, "on_hit_before", "no callback");
        return false;
    }
    if (!bind(mod, "on_hit_before"))
        return false;
    std::lock_guard lock(before_mutex);
    if (callbacks.size() >= 16) {
        refuse(mod, "on_hit_before", "16 callbacks already", true);
        return false;
    }
    auto entry = std::make_shared<Before>();
    entry->fn = fn;
    entry->user = user;
    entry->mod = mod;
    callbacks.push_back(entry);
    mod_logf(mod, KILN_LOG_INFO,
             "on_hit_before: inline entity hits on the impact worker; use the copied "
             "hit facts, not tick-only world APIs; environment kinds are unavailable");
    return true;
}
uint32_t add_rule(const Mod *mod, const EmfHitRule *rule, bool reserved) {
    note_call("hit_rule_add");
    if (!rule) {
        refuse(mod, "hit_rule_add", "no rule");
        return 0;
    }
    std::string why;
    if (!hits::rule_valid(*rule, &why)) {
        refuse(mod, "hit_rule_add", why.c_str());
        return 0;
    }
    if (rule->kinds & ~1u) {
        unsupported(mod, "hit_rule_add",
                    "environment before-damage rules are unavailable; no part of "
                    "this rule was installed");
        return 0;
    }
    if (!bind(mod, "hit_rule_add"))
        return 0;
    const auto id = rules.add(*rule, &why, reserved);
    if (!id)
        refuse(mod, "hit_rule_add", why.c_str());
    return id;
}
uint32_t api_rule_add(const EmfHitRule *rule) {
    return add_rule(caller_mod(_ReturnAddress()), rule, false);
}
bool api_rule_remove(uint32_t id) {
    note_call("hit_rule_remove");
    return rules.remove(id);
}
} // namespace
uint32_t reserve_order_rule(const Mod *mod, const EmfHitRule &rule) {
    return add_rule(mod, &rule, true);
}
void finish_order_rule(uint32_t drop, uint32_t publish) {
    if (drop) note_call("hit_rule_remove");
    rules.finish_order(drop, publish);
}
void fill_hit_rules(EmfApi *t) {
    t->on_hit_before = &api_before;
    t->hit_rule_add = &api_rule_add;
    t->hit_rule_remove = &api_rule_remove;
}
void hit_rules_shutdown() {
    KilnHandle handle = 0;
    {
        std::lock_guard lock(bind_mutex);
        stopping = true;
        handle = subscription;
        subscription = 0;
    }
    // Do not hold bind_mutex across a drain: an admitted callback can still
    // attempt registration.
    if (handle && S.combat && S.combat->hit_unsubscribe) {
        const auto rc = S.combat->hit_unsubscribe(g_owner, handle);
        if (rc != KILN_OK)
            logf(KILN_LOG_ERROR, "before-hit subscription could not drain (%d)", rc);
    }
}
} // namespace kemf
