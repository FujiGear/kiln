// SPDX-License-Identifier: MIT
// kiln.content, the Gate (DESIGN 3.2, lane G4): a data pack of a mod built for the Gate (generation 1) is that mod's registry
// edits. Its "items", "gear", "recipes", "loot" sections and the gamedata sections a registry holds ("itemdata", "perks",
// "arsenals") become one IR batch (stage alter) of the mod, composed by the registry with its other edits in load order, each
// relative op on the value beneath (the stack band, store.cpp kStackSeq). A member path a Kiln field maps one to one is that
// field (compose.cpp raw_target: the raw cover); any other path is the Advanced tier's raw path, resolved per entry on this game
// build and refused per entry where it does not resolve (the raw fallback). Gear keys are the items registry's typed fields.
//
// What has no registry form stays a data pack rule of the old path (below every registry edit, its op on the game's value, as
// for a mod built before the Gate), named in `kept` with the reason: a selector by the game's number, "@where" (it names the
// game's members; a registry edit's where takes Kiln fields), a new entry ("add"), a reference (kitbash: icon, perks, refs,
// models, "item:<name>", a GUID), a list of flags, "reset", a recipe list with a category, the "drops" section (its tables are
// Kiln ids the registry names from templates), and the gamedata sections without a registry or without its raw tier.
//
// A generation-0 pack never comes here (packs.cpp asks the mod's generation first): its document applies as it always did.
// Pure JSON in and out: no game, no store, no lock (host-tested: tests/pack_lowering_test.cpp).
#pragma once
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

// One pack document of mod (version) from source ("content/<file>.json").
Lowered lower(const ojson& doc, const std::string& mod, const std::string& version, const std::string& source);

// "Material_T1_Wood_Logs" / "game:x" / "Mod:Thing": the Kiln id a pack's item name stands for ("game:" + lower case, D3).
std::string kiln_id_of(const std::string& name);

}  // namespace kc::packlow

namespace kc {
// The Gate (packs.cpp): a mod's generation as its kiln.mod.json says it, as discover_packs last read it (0: built before the Gate,
// or not seen). packs_set_generation: discover_packs, and host tests that build PackFiles by hand.
int packs_generation(const std::string& mod);
void packs_set_generation(const std::string& mod, int generation);
}  // namespace kc
