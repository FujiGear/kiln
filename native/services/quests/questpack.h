// SPDX-License-Identifier: MIT
// Compiles mods' quests/*.json (every quest and dialogue unless it says "journal": "chat" or "native": false, NPCs, new
// knowledge) into the game's resources (questbuild.h). Portable: tools/kfc/tests runs it on Linux. docs/kiln/services/npcs.md.
#pragma once
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "nlohmann/json.hpp"
#include "questbuild.h"

namespace kiln::qb {

using ojson = nlohmann::ordered_json;

constexpr size_t kMaxBlockFile = 16u << 20;
constexpr int kMaxBlockDepth = 64;
// blocks/*.json accepts comments and trailing commas, like the managed block loader. Invalid or oversized input is discarded.
ojson parse_blocks_json(const std::string& text);

struct ModInput {
    std::string id;                  // the manifest's id
    std::vector<ojson> documents;    // quests/*.json, then quests/generated/*.json and what code defined (kiln/data/kiln-quests/native/<id>.json)
    std::vector<std::string> files;  // parallel: names for messages
    ojson audio;                     // assets/cooked/audio.json (null when the mod has none)
    std::string guid_namespace;      // assets/cook.json's guidNamespace ("" when none)
    std::vector<std::string> required_mods;  // native dependencies: a refused dependency contributes no shared tables
    bool authored_body = false;      // do not fall back to publishing the ordinary part of a body-dependent mod
    std::string dir;                 // the mod's folder (UTF-8): authored-body admission reads its cooked body cache there
    std::string body_refusal;        // set at collection: this mod's authored bodies cannot be admitted (the whole mod is refused)
    std::vector<std::string> refused_bodies;  // NPC blocks collection left out for body_refusal (another chassis): failed rows still
    struct SkippedBody { std::string npc, key, reason; };
    std::vector<SkippedBody> skipped_bodies;  // incomplete legacy models: only that NPC is left out, with a failed status row
    // The recipes kiln.content recorded for this mod (kiln/data/kiln-quests/native/<id>.recipes.json, since 0.2.0-dev.32.3):
    // each gets the player object the game's own recipes have, so the crafting menu's "new" mark clears (auto_recipe_knowledge).
    // Not native content of the mod's own: it never makes the mod "ship" native data (native_pack.cpp ships) nor fails it.
    std::vector<uint32_t> recipes;
    // The boot build's last layer (bootpack.cpp): no documents, the recipes of every mod (mod id, ids) in load order.
    bool auto_layer = false;
    std::vector<std::pair<std::string, std::vector<uint32_t>>> auto_sets;
};
// The one verified roster-body chassis (chapter 16f section 5.1): Bodies.Fisher and Bodies.Villager both lower to it.
constexpr const char* kBodyChassis = "NPC_Workshop_Fisher_Trader";

// Read access to the game's resources.
struct GameData {
    std::function<bool(const Guid&, uint32_t type, const uint8_t** data, size_t* len)> read;
    // template name -> GUID (false: unknown). Names resolve in the same data the game loads.
    std::function<bool(const std::string& name, Guid* out)> template_by_name;
    // The roster's maximum on this side (since 0.2.0-dev.29): asked only when the mods' NPCs and the collection's own
    // entries together are more than kMaxNpcs, with that total. Returns kMaxNpcs or kMaxNpcsPaged; `why` says why it is
    // kMaxNpcs (the build's refusal carries it). Not set: kMaxNpcs.
    std::function<uint32_t(uint32_t needed, std::string* why)> roster_max;
    // 16f: the running game's type registry still has the verified body layout (bodypack.h check_body_layout). Not set:
    // an NPC with an admitted "body" refuses its mod. Asked only when such an NPC is built.
    std::function<bool(std::string* why)> body_layout;
};

struct TemplateOut {
    Guid guid;
    std::string name;
    bool is_new = false;
    Bytes data;
};
struct ResourceOut {  // 16f S4: a new resource the build adds beside its templates (cloned NPC motion sequences)
    Guid guid;
    uint32_t type = 0;
    std::string name;
    Bytes data;
};
struct TextOut {
    uint32_t tag = 0;
    std::string json;  // {"en": "...", "de": "..."}
};
struct PackOut {
    bool any = false;          // something native to build
    bool ok = true;
    std::vector<std::string> errors, warnings;
    std::string shared_failure;  // missing shared inputs stop startup; one mod's template/build failure does not
    std::vector<KnowledgeDef> knowledge;
    std::vector<JournalQuestDef> quests;
    std::vector<NpcDef> npcs;
    Bytes res_knowledge, res_journal, res_npcs;
    size_t knowledge_source_size = 0;  // input length before this compile appended tables; private compaction provenance
    std::vector<TemplateOut> templates;
    std::vector<ResourceOut> resources;  // new keys only, published with the templates
    std::vector<TextOut> texts;
    std::vector<std::string> content_items, content_recipes;  // definitions for kiln.content's define()
    // The roster as built (since 0.2.0-dev.29; empty when no mod adds an NPC): the collection's NpcIds before the
    // build (sorted), the ids the build added (sorted), and the maximum it was built against.
    std::vector<uint32_t> roster_boot_ids, roster_kiln_ids;
    uint32_t roster_max = kMaxNpcs;
    // The roster could not be held (more entries than roster_max): the build failed with roster_refusal, and the
    // start must stop before any world loads (native_pack.cpp; a world without these mods' data drops their progress).
    // roster_mods: the mods that add roster entries.
    bool roster_refused = false;
    std::string roster_refusal;
    std::vector<std::string> roster_mods;
    ojson manifest;            // what Kiln.Quests/Native needs at run time (schema: npcs.md)
};

constexpr const char* kGuidKnowledge = "cb1eeb8b-f58a-4785-bf0f-6dd5437e9a5b";
constexpr const char* kGuidJournal = "33701b26-ec1d-423f-8e06-49f023b91b7f";
constexpr const char* kGuidNpcs = "377f61dc-c7b8-4e4f-830f-7d2c3e8b7fd8";

// The deterministic id of a mod's named thing (knowledge object, line, tag, ...).
Guid derive_guid(const std::string& mod, const std::string& kind, const std::string& name);
inline uint32_t derive_id(const std::string& mod, const std::string& kind, const std::string& name) {
    return fnv(derive_guid(mod, kind, name));
}

// Compiles and builds. Errors are collected: when any is reported, nothing of that mod is used (the others are built).
// An input with auto_layer builds only the recipes' knowledge (auto_recipe_knowledge), alone.
// with_auto: also the mods' recipes' knowledge (ModInput::recipes) after every mod's own; the per-mod build passes false
// and builds them as its last layer instead.
PackOut compile_pack(const std::vector<ModInput>& mods, const GameData& game, bool with_auto = true);

// ---- "auto" recipe knowledge (since 0.2.0-dev.32.3; docs/re/quests.md "The crafting menu's new mark") -----------------
// The game's crafting menus mark a recipe "new" until the player's knowledge of the recipe's id has flag 0 (seen); flag 1
// is "crafted". The server keeps both only for ids in its static player map. Every recipe of the game has one player object
// there: Flags, expectedFlags 3, no knowledge per flag, no XP, no world object. These are the same for a mod's recipe.
constexpr const char* kAutoLayer = "kiln-auto-knowledge";  // the boot build's owner/manifest name for the layer
// The player map's objects stay at or under this (the game ships 16,384 buckets for 10,744 objects; its run-time player
// map's capacity is 32,768). Ids over it are left out, with one warning.
constexpr uint32_t kAutoPlayerCap = 16384;
// The objects for `sets` (mod id, recipe ids; in load order) that `res` (the effective GameKnowledgeResource) does not
// have in either map, and that are not in `taken` (ids a mod's own knowledge has in this build). Never an error:
// an id that is there already is skipped. `added` (optional): how many per mod. Warnings: the cap. `more_player`: player
// objects the table will have besides `res`'s own (the one-pass build's mods' own), counted under the cap.
std::vector<KnowledgeDef> auto_recipe_knowledge(const uint8_t* res, size_t len,
                                                const std::vector<std::pair<std::string, std::vector<uint32_t>>>& sets,
                                                const std::set<uint32_t>& taken, std::vector<std::string>* warnings,
                                                std::map<std::string, size_t>* added = nullptr, size_t more_player = 0);
// The layer input for `mods`' recipes (auto_layer; empty auto_sets when no mod has any).
ModInput auto_layer_input(const std::vector<ModInput>& mods);

}  // namespace kiln::qb
