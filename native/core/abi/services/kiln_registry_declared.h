/* SPDX-License-Identifier: MIT
 * kiln.registry.declared v1 (since 0.2.0-dev.32; in kiln.content's DLL, a table of its own): registries mods and Kiln declare
 * themselves (the Gate, DESIGN 6.2; docs/kiln/modding/registries/declared.md). A declared registry has the tools of the
 * game's registries: Kiln names and ids, fields with types, ranges and ops, layers with owners, Conflicts in registry.json,
 * data packs ("registry" sections name it), C# OnRegistry and kiln.registry submit. Optional per mod: nothing changes for a
 * mod that declares none.
 *
 * A declaration is a registry schema document (registrySchema 1, the format of schema/registry/<registry>.json) with
 * "registry": "<mod>:<name>", "declaredBy": "<mod>", "backend": "kiln" | "binder", optional "entries" (the registry's own
 * entries and their values), "applies" (the default of every leaf) and a field's "default". A mod declares one by a file
 * registries/<name>.json in its folder (read before the stage), or by declare() before the stage. Kiln's own are "kiln:<name>"
 * (kiln:rarityRolls, kiln:lootTables, kiln:itemCosts, kiln:playerRules, kiln:modValues, kiln:toolFamilies, kiln:clearance,
 * kiln:stationMenus).
 *
 * Back-ends: "kiln" (the default): Kiln holds the values, no game memory; the declaration's entries and the entries other
 * mods add (stage add, "<their mod>:<name>") are the registry's entries. "binder": the declaring code gives the entries'
 * values (entries(), its base, below every edit, any time) and takes the resolved values back (subscribe()); a new base after
 * the stage recomposes the registry with every mod's edits on top.
 *
 * Reads: kiln.registry's read and select take a declared registry's name too (views 0 and 2); here, resolved_json() gives a
 * whole registry and read() one value. Live changes after the stage: change() (field and list edits; entries are added at the
 * start), reverted by revert() or when the owner goes.
 *
 * Conventions as kiln.registry's (kiln_registry.h): UTF-8 KilnStr in, text out copied and NUL-terminated with *out_len the
 * whole length (KILN_ERR_BUFFER_TOO_SMALL: call again); a report out of a changing member is optional and never
 * BUFFER_TOO_SMALL. Owners: 0 refused; a revoked owner KILN_ERR_REVOKED; Kiln binds each owner to its mod id as kiln.registry
 * does. A declaration of a name another source declared, or one of Kiln's registries' names, is refused (the first stays).
 * Callbacks: the KilnStr pointers are valid only during the call; fn runs on the thread that changed the values (the stage
 * thread at the stage's end, the caller of entries() or change()), never under a Kiln lock; a native fault inside it is
 * caught and the subscription removed. Any thread for every member. Append-only table: check header.size. */
#ifndef KILN_REGISTRY_DECLARED_H
#define KILN_REGISTRY_DECLARED_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_REGISTRY_DECLARED_SERVICE "kiln.registry.declared"
#define KILN_REGISTRY_DECLARED_VERSION 1u

/* A declared registry's resolved values changed (or a subscriber's first call): resolved_json() of it. */
typedef void(KILN_CALL* KilnRegistryDeclaredFn)(KilnStr registry, KilnStr resolved_json, uint64_t generation, void* user);

typedef struct KilnRegistryDeclaredApi {
    KilnServiceHeader header; /* { sizeof(KilnRegistryDeclaredApi), KILN_REGISTRY_DECLARED_VERSION } */

    /* Declares a registry from its schema document, as owner's mod (a native mod's or a plugin's owner; Kiln.Registry's
     * Registry.Declare for C#). Before the stage (from the stage on: KILN_ERR_UNAVAILABLE, the declaration waits for the next
     * start; a name nobody declared at the stage is still taken for reads and live changes). KILN_ERR_INVALID_ARGUMENT: the
     * document is refused (report: {"ok": false, "errors": [...]}, every problem found). */
    KilnResult(KILN_CALL* declare)(KilnOwner owner, KilnStr schema_json, char* report, size_t cap, size_t* out_len);

    /* A binder registry's entries, {"<kiln id>": {"<field>": <value>, ...}}, replacing the ones given before: the registry's
     * base below every edit. Only from the declaring mod's owner (Kiln's own: from Kiln's services). After the stage the
     * registry recomposes and subscribers get the new values. KILN_ERR_NOT_FOUND: no such declared registry;
     * KILN_ERR_INVALID_ARGUMENT: not a binder registry, not this owner's, or an entry that does not fit (nothing taken). */
    KilnResult(KILN_CALL* entries)(KilnOwner owner, KilnStr registry, KilnStr entries_json, char* report, size_t cap,
                                   size_t* out_len);

    /* One declared registry's resolved values: {"registry", "generation", "backend", "staged", "entries": {"<id>":
     * {"<field>": <value>}}} (before the stage: its base). KILN_ERR_NOT_FOUND: no such declared registry. */
    KilnResult(KILN_CALL* resolved_json)(KilnStr registry, char* buf, size_t cap, size_t* out_len);

    /* One value as JSON. view: KILN_REGISTRY_VIEW_BASE (0) or KILN_REGISTRY_VIEW_RESOLVED (2). KILN_ERR_INVALID_ARGUMENT: no
     * such registry or field (or another view); KILN_ERR_NOT_FOUND: no such entry; KILN_ERR_UNAVAILABLE: the entry has no
     * value of the field. */
    KilnResult(KILN_CALL* read)(uint32_t view, KilnStr registry, KilnStr id, KilnStr field, char* buf, size_t cap,
                                size_t* out_len);

    /* A live change of declared registries after the stage: one IR document of owner's mod (kiln.registry's edit IR; field
     * and list edits of declared registries only), kept as the owner's layer until revert() or the owner goes. *out (may be
     * NULL) = its handle, 0 when nothing of it was taken. report: {"accepted", "refused": [{"n", "reason"}], "handle"}.
     * KILN_ERR_UNAVAILABLE before the stage; KILN_ERR_INVALID_ARGUMENT: the document is unusable or names another mod, or the
     * owner holds 256 live changes already (or every owner's together 64 MiB of IR): revert one first.
     * revert: only the owner that made the change; another owner's handle is KILN_ERR_NOT_FOUND. */
    KilnResult(KILN_CALL* change)(KilnOwner owner, KilnStr ir_json, KilnHandle* out, char* report, size_t cap, size_t* out_len);
    KilnResult(KILN_CALL* revert)(KilnOwner owner, KilnHandle change);

    /* fn gets a declared registry's resolved values at the stage's end and after every change ("*": every declared
     * registry); at once, too, when the stage already ran. */
    KilnResult(KILN_CALL* subscribe)(KilnOwner owner, KilnStr registry, KilnRegistryDeclaredFn fn, void* user, KilnHandle* out);
    KilnResult(KILN_CALL* unsubscribe)(KilnHandle handle);

    /* Every declaration: [{"registry", "declaredBy", "source", "backend", "schema"}], and the refused ones. */
    KilnResult(KILN_CALL* list_json)(char* buf, size_t cap, size_t* out_len);
} KilnRegistryDeclaredApi;

#ifdef __cplusplus
}
#endif

#ifdef __cplusplus
#define KILN_REGISTRY_DECLARED_ASSERT static_assert
#else
#define KILN_REGISTRY_DECLARED_ASSERT _Static_assert
#endif
KILN_REGISTRY_DECLARED_ASSERT(sizeof(KilnRegistryDeclaredApi) == 80 && offsetof(KilnRegistryDeclaredApi, declare) == 8 &&
                                  offsetof(KilnRegistryDeclaredApi, entries) == 16 &&
                                  offsetof(KilnRegistryDeclaredApi, resolved_json) == 24 &&
                                  offsetof(KilnRegistryDeclaredApi, read) == 32 && offsetof(KilnRegistryDeclaredApi, change) == 40 &&
                                  offsetof(KilnRegistryDeclaredApi, revert) == 48 &&
                                  offsetof(KilnRegistryDeclaredApi, subscribe) == 56 &&
                                  offsetof(KilnRegistryDeclaredApi, unsubscribe) == 64 &&
                                  offsetof(KilnRegistryDeclaredApi, list_json) == 72,
                              "KilnRegistryDeclaredApi v1 layout (80 bytes, x64)");
#undef KILN_REGISTRY_DECLARED_ASSERT

#endif /* KILN_REGISTRY_DECLARED_H */
