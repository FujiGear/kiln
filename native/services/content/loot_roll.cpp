// SPDX-License-Identifier: MIT
// gate: binder definitions (call-scoped loot-generation floats, after the registry's table composition)
// Step 1 qualifies the seam at container generation +0xdb: completed context at RBP-0x80, inputs in R13, saved
// accepted-event host pointer at [game RSP+0x3508]. The context is inline, NOT the pointer stored in its first slot.
// Server-only provenance, on BOTH pinned builds (tests/loot_sigdb_test.py): producer S 0x1ab520 / C 0x40a220 +0x25
// keeps RCX=ProgramContext in R14, passes it to IterBegin at +0x28, and retains it through the container call +0x731.
// The container does not change R14 before this seam; the shared context builder saves/restores it. Thus R14 here
// is ProgramContext, whose first pointer is the job. items/JobStorage (S 0x65ba10 / C 0x9bfb80) returns job+0x30's
// storage; storage.kind is resolved from sigdb, as in kiln.jump. Only kind 0 (server) is admitted, even in a host.
// No world/session snapshot, process-side guess, tick-thread API, or global 'last interaction' is used.
#include <windows.h>

#include <cstddef>
#include <cstdio>
#include <cstring>

#include "../../core/src/owners_internal.h"
#include "loot_roll.h"
#include "loot_logic.h"
#include "kiln_hook.hpp"

namespace kiln::loot {
namespace {

static_assert(sizeof(KilnLootRoll) == 36 && offsetof(KilnLootRoll, base_level) == 20);
static_assert(sizeof(KilnLootStatus) == 176 && offsetof(KilnLootStatus, calls) == 16 &&
              offsetof(KilnLootStatus, reason) == 48);
static_assert(sizeof(KilnLootApi) == 32 && offsetof(KilnLootApi, status) == 24);

const KilnApi* g_api = nullptr;
KilnOwner g_owner = 0;
const KilnOwnersInternalApi* g_owners = nullptr;
Listeners g_listeners;
Counters g_counters;
kiln::MidHook2 g_hook;
std::atomic<bool> g_available{false}, g_installed{false};
const char* g_reason = "not initialized";  // set once before publication; only static strings

using JobStorageFn = void* (*)(void* job);
JobStorageFn g_job_storage = nullptr;
int64_t g_storage_kind = -1, g_context_disp = 0, g_saved_host = 0, g_level_base = 0;

KilnStr kstr(const char* text) { return {text, std::strlen(text)}; }

// No C++ objects with destructors inside an SEH frame. A fault discards only this listener's local record.
bool guarded_listener(const Listener& listener, KilnLootRoll& roll) {
    __try {
        listener.fn(&roll, listener.user);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool body(const KilnRegisters& regs, const ListenerList& listeners) {
    if (!regs.r14) return false;
    void* job = *reinterpret_cast<void**>(regs.r14);  // R14 = this interaction program's ProgramContext
    if (!job) return false;
    const auto* storage = static_cast<const uint8_t*>(g_job_storage(job));
    if (!storage) return false;
    if (!server_world(storage[g_storage_kind])) return true;  // prediction/client/unknown: not a dispatch or a fault
    if (!regs.rbp || !regs.rsp || !regs.r13) return false;
    const uintptr_t context = regs.rbp + static_cast<uintptr_t>(g_context_disp);
    const uintptr_t saved = *reinterpret_cast<const uintptr_t*>(regs.rsp + g_saved_host);
    if (!context || saved < sizeof(KilnEntity)) return false;
    const KilnEntity source = *reinterpret_cast<const KilnEntity*>(saved);
    const KilnEntity opener = *reinterpret_cast<const KilnEntity*>(saved - sizeof(KilnEntity));
    const uint32_t scene_node = *reinterpret_cast<const uint32_t*>(regs.r13);
    auto& levels = *reinterpret_cast<Levels*>(context + g_level_base);
    apply(levels, source, opener, scene_node, listeners, g_counters, guarded_listener);
    return true;
}

void guarded_body(const KilnRegisters& regs, const ListenerList& listeners) {
    __try {
        if (!body(regs, listeners)) g_counters.faults.fetch_add(1, std::memory_order_relaxed);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_counters.faults.fetch_add(1, std::memory_order_relaxed);
    }
}

void hk_context(KilnRegisters& regs) {
    if (g_listeners.empty()) return;  // one atomic load, no game-memory access on the empty fast path
    auto read = g_listeners.read();  // reader lifetime stays outside the SEH frame; no job-thread locks/reclamation
    if (const auto* list = read.get()) guarded_body(regs, *list);
}

void KILN_CALL on_owner_retiring(KilnOwner owner, void*) { g_listeners.remove_owner(owner); }

KilnResult check_owner(KilnOwner owner) {
    if (!owner) return KILN_OK;
    uint32_t grants = 0;
    return g_owners->grants(owner, &grants);  // liveness only; no grant is required for a loot listener
}

KilnResult KILN_CALL t_listen(KilnOwner owner, KilnLootFn fn, void* user, KilnHandle* out) {
    if (out) *out = 0;
    if (!fn || !out) return KILN_ERR_INVALID_ARGUMENT;
    if (!g_installed.load(std::memory_order_acquire)) return KILN_ERR_UNAVAILABLE;
    return g_listeners.listen(owner, fn, user, out, check_owner);
}

KilnResult KILN_CALL t_unlisten(KilnHandle handle) { return g_listeners.unlisten(handle); }

KilnResult KILN_CALL t_status(KilnLootStatus* out) {
    if (!out || out->size < sizeof(KilnLootStatus)) return KILN_ERR_INVALID_ARGUMENT;
    KilnLootStatus status{};
    status.size = sizeof status;
    status.available = g_available.load(std::memory_order_acquire);
    status.installed = g_installed.load(std::memory_order_acquire);
    status.listeners = g_listeners.count();
    status.calls = g_counters.calls.load(std::memory_order_relaxed);
    status.changed = g_counters.changed.load(std::memory_order_relaxed);
    status.refused = g_counters.refused.load(std::memory_order_relaxed);
    status.faults = g_counters.faults.load(std::memory_order_relaxed);
    std::snprintf(status.reason, sizeof status.reason, "%s", g_reason);
    *out = status;
    return KILN_OK;
}

const KilnLootApi kTable = {{sizeof(KilnLootApi), KILN_LOOT_VERSION}, &t_listen, &t_unlisten, &t_status};

bool constant(const char* name, int64_t& out) { return g_api->constant(kstr(name), &out) == KILN_OK; }

void install() {
    if (!g_api->feature(kstr("content.loot_roll"))) { g_reason = "content.loot_roll is unavailable"; return; }
    uintptr_t site = 0;
    if (g_api->symbol(kstr("content/LootContextBuilt"), &site) != KILN_OK || !site) {
        g_reason = "content/LootContextBuilt did not resolve";
        return;
    }
    int64_t displacement = -1, offset = 0, range_min = 0, range_max = 0;
    if (!constant("content/loot.context.rbp_disp8", displacement) || displacement < 0 || displacement > 255 ||
        !constant("content/loot.accepted_host.rsp", g_saved_host) || g_saved_host < 0 ||
        !constant("content/loot.level.base", g_level_base) || g_level_base < 0 ||
        !constant("content/loot.level.offset", offset) || offset != g_level_base + 4 ||
        !constant("content/loot.level.range_min", range_min) || range_min != g_level_base + 8 ||
        !constant("content/loot.level.range_max", range_max) || range_max != g_level_base + 12) {
        g_reason = "loot context frame/field captures did not resolve or are not contiguous";
        return;
    }
    g_context_disp = displacement < 128 ? displacement : displacement - 256;  // sigdb's d8 is unsigned
    uintptr_t job_storage = 0;
    if (g_api->symbol(kstr("items/JobStorage"), &job_storage) != KILN_OK || !job_storage) {
        g_reason = "items/JobStorage did not resolve";
        return;
    }
    g_job_storage = reinterpret_cast<JobStorageFn>(job_storage);
    if (!constant("storage.kind", g_storage_kind) || g_storage_kind < 0) {
        g_reason = "storage.kind did not resolve";
        return;
    }
    g_owners = static_cast<const KilnOwnersInternalApi*>(g_api->service(kstr(KILN_OWNERS_INTERNAL_SERVICE), 1));
    if (!g_owners || g_owners->header.size < offsetof(KilnOwnersInternalApi, grants) + sizeof g_owners->grants ||
        !g_owners->grants) {
        g_reason = "owner liveness is unavailable";
        return;
    }
    const auto* hooks = kiln::hooks_v2(g_api);
    KilnHandle observer = 0;
    if (!hooks || hooks->header.size < offsetof(KilnHooksApi, subscribe_owner_retiring) + sizeof hooks->subscribe_owner_retiring ||
        !hooks->subscribe_owner_retiring ||
        hooks->subscribe_owner_retiring(g_owner, on_owner_retiring, nullptr, &observer) != KILN_OK) {
        g_reason = "owner cleanup is unavailable";
        return;
    }
    g_available.store(true, std::memory_order_release);
    if (!g_hook.install(g_api, g_owner, site, &hk_context, "content/LootContextBuilt")) {
        g_reason = g_hook.error() ? g_hook.error() : "loot context mid-hook installation failed";
        return;
    }
    g_reason = "";
    g_installed.store(true, std::memory_order_release);
}

}  // namespace

void main(const KilnApi* api, KilnOwner owner) {
    g_api = api;
    g_owner = owner;
    install();
    char line[256];
    const int n = std::snprintf(line, sizeof line, "loot: available %u, installed %u%s%s",
                              unsigned(g_available.load()), unsigned(g_installed.load()),
                              *g_reason ? ": " : "", g_reason);
    if (n > 0) api->log(owner, g_installed.load() ? KILN_LOG_INFO : KILN_LOG_WARN, kstr(line));
    // Always published: status explains failure, listen refuses safely when the hook is unavailable.
    api->register_service(owner, kstr(KILN_LOOT_SERVICE), &kTable);
}

}  // namespace kiln::loot
