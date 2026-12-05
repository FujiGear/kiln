// SPDX-License-Identifier: MIT
// kiln.ui.entitycheck inside kiln-core (abi/services/kiln_ui_entity_check.h is the public table): what
// ui_entity_check.cpp (the rules, plain C++ over CheckEnv, host-tested by native/core/tests/ui_entity_check_test.cpp)
// takes from its host. Production: ui_entity_check_service.cpp (sigdb, kiln.hooks, the server world's components and
// singletons, the structured-exception guards).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>

#include "services/kiln_hooks.h"
#include "services/kiln_ui_entity_check.h"

namespace kiln::entitycheck {

struct CheckEnv {
    // sigdb::qualified: the running build is one the feature was measured on, every measured value its own (else why)
    bool (*qualified)(const char* feature, std::string* why) = nullptr;
    bool (*feature_open)(const char* name) = nullptr;
    bool (*symbol)(const char* name, uintptr_t* out) = nullptr;
    bool (*constant)(const char* name, int64_t* out) = nullptr;
    KilnResult (*hook_mid)(uintptr_t target, const char* label, KilnMidFn fn) = nullptr;
    bool (*subscribe_tick)(void (*fn)(void* user), void* user) = nullptr;  // the server world's Post, tick thread
    bool (*owner_alive)(KilnOwner owner) = nullptr;
    // the server world (tick thread only), 0 = none; its components (GetComponent: dynamic, GetTemplateComponent:
    // template data) and singletons, 0 = none; guarded reads of game memory
    uintptr_t (*world)() = nullptr;
    uintptr_t (*component)(uintptr_t world, uint32_t hash, uint32_t entity) = nullptr;
    uintptr_t (*template_component)(uintptr_t world, uint32_t hash, uint32_t entity) = nullptr;
    uintptr_t (*singleton)(uintptr_t world, const char* name) = nullptr;
    bool (*read)(void* dst, uintptr_t src, size_t n) = nullptr;
    // the game's code under structured-exception guards (false = it faulted):
    //   the candidate test fn(out, block, 0, target, 0, 0, perm, 0.0f) from inside the query update's hook
    bool (*call_candidate)(uintptr_t fn, uint8_t* out, uintptr_t block, uint32_t target, uint8_t perm) = nullptr;
    //   bool fn(a, b): the buff, daytime and toggle lock helpers
    bool (*call_bool)(uintptr_t fn, uintptr_t a, uintptr_t b, bool* out) = nullptr;
    //   PlayerPermissions(&out, id, infos)
    bool (*call_permissions)(uintptr_t fn, uint32_t id, uintptr_t infos, uint8_t* out) = nullptr;
    //   GuidToSeq(&guid)
    bool (*call_guid_to_seq)(uintptr_t fn, uintptr_t guid, uint32_t* out) = nullptr;
    //   the sequence lookup fn(id, registry)
    bool (*call_sequence)(uintptr_t fn, uint32_t id, uintptr_t registry, uintptr_t* out) = nullptr;
    bool (*call_done)(KilnUiEntityCheckDoneFn fn, uint64_t id, uint32_t why, const char* reason, void* user) = nullptr;
    // since 0.2.0-dev.32.17: Kiln's protection (kiln.gameplay.protect host_denies with Interact; tick thread): true when
    // a protected object (*object) or a zone (*zone) denies `player` the entity `target`. nullptr or false: nothing more
    bool (*protect_denies)(uint32_t player, uint32_t target, uint32_t* object, uint32_t* zone) = nullptr;
    void (*log)(int level, const char* text) = nullptr;
};
CheckEnv& env();

const KilnUiEntityCheckApi* table();
void owner_retired(KilnOwner owner);
void reset_for_tests();
// the hook handlers (the tests call them as the game's code would)
void KILN_CALL on_query(KilnRegisters* r, void*);
void KILN_CALL on_geometry(KilnRegisters* r, void*);
void KILN_CALL on_offered(KilnRegisters* r, void*);
void on_server_tick(void*);

}  // namespace kiln::entitycheck
