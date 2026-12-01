// SPDX-License-Identifier: MIT
// The client gate's list, what kiln.json's "preview" lifts of it, and the build record's holds (gates.h).
#include "gates.h"

#include <algorithm>
#include <mutex>

#include "kiln_api.h"
#include "log.h"
#include "services/kiln_caps.h"

#include "kiln_gates.g.h"  // kBuiltIn, from native/core/gates/*.json
// the release hold of Kiln's interpreter for ShroudForge mods (sfi_release_policy.h)
#include "sfi_release_policy.h"

namespace kiln::gates {
namespace {
const Gate* g_list = kBuiltIn;
std::mutex g_mutex;
std::vector<Held> g_base;  // what the list holds on this side after "preview", with the release policy's rows
std::vector<Held> g_held;  // g_base with the build record's holds (g_build)
bool g_configured = false;  // g_base is set (configure(), or held_locked() before it)
// the release policy's rows (sfi_release_policy.h) join what the list holds, each replacing the
// list's row of that name. Always with the compiled list; with a test list only through use_policy_list_for_tests.
bool g_policy = true;

// g_mutex held. The names it added, for configure()'s log line.
std::vector<std::string> add_policy(std::vector<Held>& held) {
    std::vector<std::string> names;
    if (!g_policy) return names;
    for (Held& p : sfi_release_policy::forced(g_list)) {
        std::erase_if(held, [&](const Held& h) { return h.name == p.name; });
        names.push_back(p.name);
        held.push_back(std::move(p));
    }
    std::sort(held.begin(), held.end(), [](const Held& a, const Held& b) { return a.name < b.name; });
    return names;
}

// The running exe's build record holds (set_build_holds), sorted by name: added after the list, "preview" and the
// release policy, each replacing a row of the same name.
std::vector<Held> g_build;
void add_build(std::vector<Held>& held) {
    for (const Held& b : g_build) {
        std::erase_if(held, [&](const Held& h) { return h.name == b.name; });
        held.push_back(b);
    }
    std::sort(held.begin(), held.end(), [](const Held& a, const Held& b) { return a.name < b.name; });
}

bool capability_name(std::string_view n) {  // kiln.caps' name rule (caps.cpp name_ok)
    if (n.empty() || n.size() > 96) return false;
    for (const char c : n)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '.' || c == '_' ||
              c == '/' || c == '-'))
            return false;
    return true;
}

std::vector<Held> all_of(const Gate* list, int side_code) {
    std::vector<Held> out;
    for (const Gate* g = list; g && g->name; ++g) {
        if (side_code >= 0 && g->side != kBoth && g->side != static_cast<uint32_t>(side_code)) continue;
        out.push_back({g->name, std::string(KILN_CAP_GATE_TEXT) + (g->checks ? g->checks : "")});
    }
    std::sort(out.begin(), out.end(), [](const Held& a, const Held& b) { return a.name < b.name; });
    return out;
}

// g_mutex held: g_held from g_base and g_build.
void merge_locked() {
    g_held = g_base;
    add_build(g_held);
}

// g_mutex held. The early safe-idle exit never calls configure().
const std::vector<Held>& held_locked() {
    if (!g_configured) {
        g_base = all_of(g_list, -1);
        add_policy(g_base);
        g_configured = true;
        merge_locked();
    }
    return g_held;
}
}  // namespace

std::string build_hold_text(std::string_view reason) {
    return std::string(kBuildHoldText) + std::string(reason) + std::string(kBuildHoldTail);
}

void set_build_holds(const std::vector<BuildHeld>& holds) {
    std::vector<Held> rows;
    std::vector<const BuildHeld*> named;  // new since the last call: one kiln.log line each
    {
        std::lock_guard lock(g_mutex);
        for (const BuildHeld& h : holds) {
            if (!capability_name(h.name)) {
                KLOG_W("hold: the build record holds %s '%s', which is no capability name; ignored", h.kind, h.name.c_str());
                continue;
            }
            if (std::any_of(rows.begin(), rows.end(), [&](const Held& r) { return r.name == h.name; })) continue;
            rows.push_back({h.name, build_hold_text(h.reason)});
            if (std::none_of(g_build.begin(), g_build.end(), [&](const Held& b) { return b.name == h.name; }))
                named.push_back(&h);
        }
        std::sort(rows.begin(), rows.end(), [](const Held& a, const Held& b) { return a.name < b.name; });
        g_build = std::move(rows);
        held_locked();
        merge_locked();
    }
    for (const BuildHeld* h : named)
        KLOG_W("hold: %s %s is off on this game build: %s", h->kind, h->name.c_str(), h->reason.c_str());
}

void use_list_for_tests(const Gate* list) {
    std::lock_guard lock(g_mutex);
    g_list = list ? list : kBuiltIn;
    g_policy = !list;  // the release policy follows the compiled list (sfi_release_policy.h)
    g_base.clear();
    g_held.clear();
    g_build.clear();
    g_configured = false;
}

void use_policy_list_for_tests(const Gate* list) {
    std::lock_guard lock(g_mutex);
    g_list = list ? list : kBuiltIn;
    g_policy = true;
    g_base.clear();
    g_held.clear();
    g_build.clear();
    g_configured = false;
}

void configure(uint32_t side, bool preview_all, const std::vector<std::string>& preview) {
    std::lock_guard lock(g_mutex);
    const std::vector<Held> every = all_of(g_list, -1);
    std::vector<Held> mine = all_of(g_list, side == KILN_SIDE_CLIENT ? kClient : kServer);
    for (const std::string& p : preview)
        if (std::none_of(every.begin(), every.end(), [&](const Held& h) { return h.name == p; }))
            KLOG_W("config: \"preview\" names '%s', which is not a capability held for a game test; ignored", p.c_str());
    const size_t total = mine.size();
    if (preview_all)
        mine.clear();
    else
        std::erase_if(mine, [&](const Held& h) { return std::find(preview.begin(), preview.end(), h.name) != preview.end(); });
    const size_t listed = mine.size();
    const std::vector<std::string> policy = add_policy(mine);  // after "preview": it never lifts these
    g_base = std::move(mine);
    g_configured = true;
    merge_locked();  // the build record's holds: after "preview" too
    if (total)
        KLOG_I("gate: %zu of %zu capabilities held until their game test%s", listed, total,
               preview_all ? " (kiln.json \"preview\": all lifted)" : total != listed ? " (the rest lifted by kiln.json \"preview\")" : "");
    for (const std::string& name : policy)
        KLOG_I("gate: %s stays held by the release policy (kiln.json \"preview\" does not lift it)", name.c_str());
}

std::vector<Held> held() {
    std::lock_guard lock(g_mutex);
    return held_locked();
}

bool is_held(std::string_view name) {
    std::lock_guard lock(g_mutex);
    const std::vector<Held>& h = held_locked();
    const auto it = std::lower_bound(h.begin(), h.end(), name, [](const Held& a, std::string_view n) { return a.name < n; });
    return it != h.end() && it->name == name;
}

}  // namespace kiln::gates
