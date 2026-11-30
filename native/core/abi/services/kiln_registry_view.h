/* SPDX-License-Identifier: MIT
 * kiln.registry.view v1 (since 0.2.0-dev.32): one read-only view over every registry and every other resource type the
 * game has, under Kiln names. kiln.registry v1 and kiln.registry.live v1 are unchanged; this is a separate table.
 *
 * Views (docs/kiln/modding/registries/views.md):
 *  - stable views are the registries (items, recipes, loot, drops, balance and every later one, from Kiln's registry
 *    schemas): their fields read through the registry's resolved view (kiln.registry read with KILN_REGISTRY_VIEW_RESOLVED),
 *    mapped and proven per game build as the registry is; they are written through kiln.registry / kiln.registry.live only.
 *  - advanced views are every other resource type of the running build (quests, NPC dialogs, materials, UI data, ...): Kiln
 *    names derived from the game's reflection on the first build Kiln maps ("npcDialog", "rewardItems[].count") and kept by
 *    Kiln's alias table when a game update renames a type or a member. Tier Advanced (D5): verified per game build (a field
 *    is readable when its member resolves on this build's reflection), not lab-proven; read-only here. A field a registry
 *    covers names that registry field ("coveredBy"), the stable way to the same data.
 * Ids are Kiln ids ("game:<stable name>", the debug name in lower case with the registries' clash suffixes; an entry without
 * a name "game:<view in lower case>_<first 8 hex digits of its GUID>"; since 0.2.0-dev.32 a resource in several parts, such as
 * the world scene's chunks, is one entry per part: part 0 the resource's id, part k "<id>.p<k>"; on an advanced view the selector
 * "guid:<GUID>" names the entries of the resource with that GUID, the game's GUID text, part 0 first). Fields are Kiln paths ("xpReward", "rewardItems",
 * "rewardItems[2].count"; a list's element by index). No member of this table takes or gives a game type, member, offset or
 * address.
 *
 * Values (JSON): numbers, true/false, enum and flag values by Kiln name, ids (another view's entry when one has the GUID, else
 * the GUID text; null for none), text, lists (a list of structs: objects with flat dotted Kiln keys).
 *
 * Variants (since 0.2.0-dev.32 J1d, table size 56): a member that holds one of several kinds of value (a template's components,
 * a sequence's events, a collider's shapes) is a field of type "variant" (one member) or a list with element "variant"; its
 * "kinds" are Kiln names ("lifeTime", from the type's last name, kept by the alias table), each with fields of its own
 * (kind_fields_json). A path names a kind with a selector: "components[lifeTime].lifeTime" (the first component of that kind),
 * "components[lifeTime#1].lifeTime" (the second), "components[lifeTime]" (the component whole), "components[3]" (the fourth,
 * whatever its kind); a kind read whole is an object of its fields with "$kind", its Kiln name. A field a registry row maps at
 * one element (an index, a kind's k-th: "components[level].dataStorage[0]" is creatures.level) lists it in "covers".
 * Read-only here: an edit is a registry edit of the field that covers it (Kiln.Registry's RegistryStage.View), with the mod's
 * owner. A 48-byte table (dev.32 beta) has no kind_fields_json, a 56-byte one no read_many_json: check header.size before calling
 * them.
 *
 * Conventions: strings in are UTF-8 KilnStr (ptr may be NULL only when len is 0), at most 1024 bytes (a selector 4096); text
 * out is copied into buf, NUL-terminated, cut at cap, *out_len (may be NULL) = the whole length without the NUL; buf may be
 * NULL only when cap is 0. KILN_OK: buf holds the JSON below; KILN_ERR_BUFFER_TOO_SMALL: call again with cap >= *out_len + 1 (since
 * 0.2.0-dev.32 the same call made next on the same thread, within 2 s, copies the answer the first one made instead of making it
 * again when it fits, no registry change was applied or published and no world started or stopped since; else it reads again).
 * A refusal returns its code AND copies the reason (plain text, Kiln words) into buf the same way:
 *  - KILN_ERR_UNAVAILABLE: not now or not here (before the registry stage ran, when the game's resources are resident; a field
 *    a kind of member the view cannot read; a field this entry has no value of; a stable field not mapped on this build);
 *  - KILN_ERR_NOT_FOUND: no such view, entry or field on this game build;
 *  - KILN_ERR_INVALID_ARGUMENT: a string over its limit or not UTF-8 sized, an empty selector, a malformed index;
 *  - KILN_ERR_INTERNAL (since 0.2.0-dev.32): the answer could not be made (out of memory, the game's text in bytes that are not
 *    UTF-8): no exception leaves the table.
 * Refusals are per entry and per field: one entry without a member never hides the others (entry_json lists both). kiln.log
 * gets each distinct refusal once.
 *
 * Threads: any thread. Advanced reads decode the resident resource bytes under kiln.content's store lock, so they never see
 * a half-written value and wait for a pack application in progress; keep them off hot paths (a read walks the reflection).
 * The catalog is built once per process at the first call after the stage; an advanced view's entries are listed when first
 * needed and again when its type's resources change (it reads every entry's name: about 0.2 s for the server's 4,268 item
 * infos or 12,269 templates on the lab). entry_json of a resource with long lists decodes all of them (up to about 1.2 s on
 * the lab). A stable view reads the registry's resolved values, prepared once per start: at the game's load when Kiln.Host sees
 * a mod that uses RegistryViews or the registry API, else on Kiln's worker from this table's first call (a stable read meanwhile
 * waits for it: seconds). Make first calls off the game's thread (a worker, a load screen). A call holds back no other
 * call of this table: only a call that needs the same view's listing waits for it, and a call keeps the listing it started on.
 */
#ifndef KILN_REGISTRY_VIEW_H
#define KILN_REGISTRY_VIEW_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_REGISTRY_VIEW_SERVICE "kiln.registry.view"
#define KILN_REGISTRY_VIEW_VERSION 1u

typedef struct KilnRegistryViewApi {
    KilnServiceHeader header; /* { sizeof(KilnRegistryViewApi), KILN_REGISTRY_VIEW_VERSION } */
    /* Every view: {"format": 1, "views": [{"name", "tier": "stable" | "advanced", "fields": n, "registry"?, "entries"?
     * (advanced, once listed), "truncated"?}], "advanced"?: why there are no advanced views here}. */
    KilnResult(KILN_CALL* views_json)(char* buf, size_t cap, size_t* out_len);
    /* One view's fields: {"view", "tier", "fields": [{"path", "type": "int" | "float" | "bool" | "enum" | "flags" | "time" |
     * "id" | "text" | "list" | "struct" | "unread", "element"?, "values"?, "ref"?: the view its ids name, "readOnly",
     * "state": "readable" | "unread" | "removed" (advanced) or "mapped" | "unmapped" | "unproven" | "removed" (stable),
     * "reason"?, "coveredBy"?: "<registry>.<field>" (of several: the one that maps the member one to one, else the one whose own
     * member it is, never a formula that only reads it), "exact"?: that field holds the same number or true/false (false: a
     * formula, an enum's or flags' own Kiln names, another conversion)}], "truncated"?}. */
    KilnResult(KILN_CALL* fields_json)(KilnStr view, char* buf, size_t cap, size_t* out_len);
    /* One field of one entry, as JSON. */
    KilnResult(KILN_CALL* read)(KilnStr view, KilnStr id, KilnStr field, char* buf, size_t cap, size_t* out_len);
    /* The ids a selector names, as a JSON array in the view's order: an id, a case-insensitive glob over ids ("game:quest_*",
     * "*"), or an entry's debug name. */
    KilnResult(KILN_CALL* select)(KilnStr view, KilnStr selector, char* buf, size_t cap, size_t* out_len);
    /* Every field of one entry: {"view", "id", "tier", "fields": {"<path>": value}, "refused": {"<path>": "<reason>"}}
     * (a list's element fields come inside the list's value). */
    KilnResult(KILN_CALL* entry_json)(KilnStr view, KilnStr id, char* buf, size_t cap, size_t* out_len);
    /* (since 0.2.0-dev.32 J1d; header.size >= 56) The fields of one kind of a variant field, kind = "<field>[<kind>]"
     * ("components[lifeTime]", a nested one "components[colliderResourceComponent].colliders[].dataArray[sphereColliderData]"):
     * {"view", "field": the variant field's path, "kind", "tier": "advanced", "fields": [rows as fields_json's, paths from the
     * view's root ("components[lifeTime].lifeTime")], "truncated"?}. Derived at the first call that needs a kind, then kept.
     * Rows (here and in fields_json) gain "kinds" (a variant's Kiln kind names), "kindsRefused" ({name: reason}: a name two of
     * its types derive, a pinned kind whose type is gone), "entry" (the covering registry's entries are this view's),
     * "covers" ([{"at": a Kiln path with indices or kinds, "by": "<registry>.<field>", "exact", "entry"?, "writable"?}]). A view
     * of views_json may name "entryView": a registry whose entries are an advanced view's (impacts, creatures and storage:
     * templates). KILN_ERR_INVALID_ARGUMENT: not a kind selector. */
    KilnResult(KILN_CALL* kind_fields_json)(KilnStr view, KilnStr kind, char* buf, size_t cap, size_t* out_len);
    /* (since 0.2.0-dev.32; header.size >= 64) Many fields of many entries in one call, each value and each refusal as read gives
     * it: one preparation, one listing and one resolution of each field for the whole call (a world's every template or chunk part
     * read one field a call costs a call each). request: UTF-8 JSON, at most 4 MiB:
     *   {"ids": ["<id>" | "guid:<GUID>", ...] (at most 65536, in the answer's order) | "<selector>" (as select: "*" every entry
     *    in the view's order), "fields": ["<field>", ...] (at most 256 paths, as read takes them), "reasons"?: true (default) |
     *    false (no per-entry reasons)}
     * answer: {"view", "fields": [the paths asked], "refused"?: {"<k>": "<reason>"} (a field no entry reads on this build: no such
     *   field, a malformed path, a kind the view cannot read), "entries": [{"id", "guid"? (advanced views: the resource's GUID
     *   text), "values": [one per field, null where refused], "refused"?: [<k>, ...] (fields this entry has no value of),
     *   "reasons"?: {"<k>": "<reason>"}} | {"id": <as asked>, "missing": "<reason>"} (no such entry)]}.
     * A field path with "[]" and no index (here and in read, advanced views) reads one member of every element of one list, in
     * the list's order: "entities[].templateIndex" is a list of every entity's template index, without reading the elements'
     * other members ([] once in a path, no index or kind below it). A call reads at most 65536 entries (a selector's too),
     * 1048576 values (entries x fields) and answers at most 64 MiB, checked while the answer is made.
     * KILN_ERR_INVALID_ARGUMENT: a request not of that form, or over one of those bounds (ask fewer a call). */
    KilnResult(KILN_CALL* read_many_json)(KilnStr view, KilnStr request, char* buf, size_t cap, size_t* out_len);
} KilnRegistryViewApi;

#ifdef __cplusplus
}
#define KILN_REG_VIEW_ASSERT static_assert
#else
#define KILN_REG_VIEW_ASSERT _Static_assert
#endif
KILN_REG_VIEW_ASSERT(sizeof(KilnRegistryViewApi) == 64 && offsetof(KilnRegistryViewApi, views_json) == 8 &&
    offsetof(KilnRegistryViewApi, fields_json) == 16 && offsetof(KilnRegistryViewApi, read) == 24 &&
    offsetof(KilnRegistryViewApi, select) == 32 && offsetof(KilnRegistryViewApi, entry_json) == 40 &&
    offsetof(KilnRegistryViewApi, kind_fields_json) == 48 && offsetof(KilnRegistryViewApi, read_many_json) == 56,
    "KilnRegistryViewApi v1 (dev.32 tail: kind_fields_json, read_many_json)");
#undef KILN_REG_VIEW_ASSERT
#endif
