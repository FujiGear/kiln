// SPDX-License-Identifier: MIT
// kiln.registry.declared v1's C table (native/core/abi/services/kiln_registry_declared.h) over declared.h's Host: the argument
// and owner checks and the copies out. stage_service.cpp binds it to the core (owner ids through kiln.internal.owners, the
// built-in schema, an SEH guard for subscribers) and registers it; registry_declared_table_test binds fakes on the host.
#pragma once

#include <string>

#include "declared.h"
#include "services/kiln_registry_declared.h"

namespace kc::registry::declared {

struct TableEnv {
    // The mod id Kiln binds an owner to (empty: no such owner, or no mod id); *revoked: revoked or never made.
    std::string (*bound_mod)(KilnOwner owner, bool* revoked) = nullptr;
    // The core's id of the owner ("mod:busy-hands", "service:kiln-items", "kiln.blocks"): whether it is Kiln's own (kiln:
    // registries' entries come from Kiln's services and Kiln's managed components only).
    std::string (*owner_text)(KilnOwner owner) = nullptr;
    // The built-in registries (names a declaration may not take, refs it may name): the generated schema.
    const Schema* (*known)() = nullptr;
    // Calls fn(registry, text, generation, user); false: it faulted (the subscription is removed).
    bool (*call)(KilnRegistryDeclaredFn fn, KilnStr registry, KilnStr text, uint64_t generation, void* user) = nullptr;
};
// Binds the table to env and host (once, before it is registered; a later call replaces them) and returns it.
const KilnRegistryDeclaredApi* table(const TableEnv& env, Host* host);
// Kiln's own owners: a Kiln service DLL's ("service:..."), the managed host's ("host") and its Kiln components ("kiln...").
bool kiln_owner(const std::string& owner_text);
// kiln-content.dll (declared_service.cpp): Kiln's own declarations, the enabled mods' registries/*.json, the table registered
// and owner revokes routed to host(). stage_service.cpp's bind_service calls it with its owner helpers.
void bind_service(std::string (*bound_mod)(KilnOwner owner, bool* revoked), std::string (*owner_text)(KilnOwner owner));

}  // namespace kc::registry::declared
