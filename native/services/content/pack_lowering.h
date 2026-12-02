// SPDX-License-Identifier: MIT
// kiln.content, the Gate (DESIGN 3.2, lane G4): a data pack of a mod built for the Gate (generation 1) is that mod's registry
// edits. Its "items", "gear", "recipes", "loot" sections and the gamedata sections a registry holds ("itemdata", "perks",
// "arsenals") become one IR batch (stage alter) of the mod, composed by the registry with its other edits in load order, each
// relative op on the value beneath (the stack band, store.cpp kStackSeq). A member path a Kiln field maps one to one is that
// field (compose.cpp raw_target: the raw cover); any other path is the Advanced tier's raw path, resolved per entry on this game
// build and refused per entry where it does not resolve (the raw fallback). Gear keys are the items registry's typed fields.
//
// What has no registry form stays a data pack rule of the old path (below every registry edit, its op on the game's value, as
// for a mod built before the Gate), named in `kept` with the reason and the registry form to use instead: a selector by the
// game's number, "@where" (it names the game's members; a registry edit's where takes Kiln fields), a new entry ("add": the
// registry's add with "like"), a reference (kitbash: icon, perks, refs, models, "item:<name>", a GUID), a list of flags, "reset",
// a recipe list with a category, the "drops" section (its tables are Kiln ids the registry names from templates), "templates"
// and "sequences" (no registry holds them: a new one is the registry's add with "like", G6; an existing one's member is the
// Advanced tier's raw entry, G5a). Review of G4: "buffs" and "skills" are their registries' edits too (a buff or skill node by
// its 0x id is its Kiln id, game:buff_<id> / game:skill_<id>; a member a Kiln field maps one to one is that field, FieldOf).
// pack-own-items (32.11): a rule naming one of the mod's own added entries (and a recipe list naming one of its own added items)
// stays too (Added, below); the stage would read its debug name as game:<lower case>, which no entry is.
//
// A generation-0 pack never comes here (packs.cpp asks the mod's generation first): its document applies as it always did.
// Pure JSON in and out: no game, no store, no lock (host-tested: tests/pack_lowering_test.cpp).
#pragma once
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace kc::packlow {

using ojson = nlohmann::ordered_json;

struct Lowered {
    nlohmann::json ir;              // one IR document (stage alter) of the converted rules; null: nothing converted
    ojson rest;                     // the document without what was converted: what the old path applies
    std::vector<std::string> kept;  // "items 0x1234: stays a data pack rule (...): <why>", one per rule or key
    size_t edits = 0;               // the IR's edits
};

// The sections lower() reads (the others pass through to the old path untouched).
bool reads_section(const std::string& section);

// The Kiln field a member path of an entry of registry is one to one on this build (registry_live.h registry_one_to_one over the
// stage's regmap): *field, and the value in Kiln's words (an enum's game name as Kiln's). false + *why: none. Review of G4: the
// "buffs" and "skills" sections' registries take no raw path (their schemas refuse game paths), so their members are lowered
// through it; without one (no registry this start) those sections stay data pack rules, named.
using FieldOf = std::function<bool(const std::string& registry, const std::string& path, const nlohmann::json& value, std::string* field,
                                   nlohmann::json* kiln, std::string* why)>;

// pack-own-items (32.11): the entries a mod's data packs add, per registry its rules edit, by name in lower case: the names of the
// "add" lists of a section of that registry ("items" holds the names of items.add and itemdata.add; "loot" names items too, a
// loot entry being its item's). One document's here; packs.cpp merges every document of a mod built for the Gate.
using Added = std::map<std::string, std::set<std::string>>;
Added added_names(const ojson& doc);
void merge_added(Added* into, const Added& from);

// One pack document of mod (version) from source ("content/<file>.json"). added: what the mod's other documents add (the
// document's own adds are always read). A rule whose selector names one of the mod's own added entries in its "<mod>."
// namespace (exactly or by glob, any case), and a recipe list naming such an item, stay data pack rules of the old path: such an
// entry becomes a registry entry only at a world's begin (registry_entries.h, adopted as <mod>:<name>), after the stage, and
// the old path applies the rule to it as it did before the Gate (debug-name selectors, older definitions keep their path).
Lowered lower(const ojson& doc, const std::string& mod, const std::string& version, const std::string& source, const FieldOf& field_of = {},
              const Added* added = nullptr);

// "Material_T1_Wood_Logs" / "game:x" / "Mod:Thing": the Kiln id a pack's item name stands for ("game:" + lower case, D3).
std::string kiln_id_of(const std::string& name);

}  // namespace kc::packlow

namespace kc {
// The Gate (packs.cpp): a mod's generation as its kiln.mod.json says it, as discover_packs last read it (0: built before the Gate,
// or not seen). packs_set_generation: discover_packs, and host tests that build PackFiles by hand.
int packs_generation(const std::string& mod);
void packs_set_generation(const std::string& mod, int generation);
// Review of G4: the one-to-one fields the buffs and skills sections are lowered to (registry_one_to_one over the stage's regmap),
// set by the registry stage when it reads its regmap; empty before (those sections stay data pack rules, named). Both readers of
// a pack (the stage's registry_sections, each world's stage_pack) take the same, so their batches and hashes agree.
void packs_set_field_of(packlow::FieldOf field_of);
}  // namespace kc
