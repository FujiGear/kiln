// SPDX-License-Identifier: MIT
// kiln.content, the Gate (lane G4; DESIGN 3.2, owner decision D6): the old code APIs as front-ends for mods built for the Gate.
// A generation-1 mod's ContentEntry.Set / Content.Set, Content.Apply and block rules (BlockRuntime.AddRules -> apply_json) are its
// registry edits where a Kiln field maps the path one to one (registry_live_content_field): one retained live change per owner
// (kiln.registry.live begin/submit/commit, MANUAL), replaced whole in one turn at each write, so the owner's layer of each field
// is its last write, composed with every other writer by the registry's rules in its generation's band (above every older mod,
// in load order; each relative op on the value beneath). Revoking the owner takes the change out as any live change.
// What no Kiln field maps one to one (a raw member, a reference, a list, a converted field, an entry the registry does not hold)
// stays the old code band, as for a mod built before the Gate, and is named once per mod and path in kiln.log.
// A mod built before the Gate (generation 0) never comes here: its writes are the code band exactly as before.
// Threads: the tick thread, as the APIs it serves (registry_live enforces the world thread); takes the store's lock.
#pragma once
#include <string>
#include <vector>

#include "kiln_api.h"
#include "nlohmann/json.hpp"

namespace kc::codefront {

using ojson = nlohmann::ordered_json;

// The owner's mod is built for the Gate (*mod: its id). false: generation 0, or an owner bound to no mod (Kiln's own).
bool gate_owner(KilnOwner owner, std::string* mod);

// One value of a path of one entry of registry ("items", "recipes", "loot"), named by its Kiln id or debug name (the stage reads
// a debug name as game:<lower case>), as the owner's registry edit. value: a plain value or an op, as data packs write it (the
// game's enum names). false + *why: not a registry edit; the caller writes the old code band.
bool set(KilnOwner owner, const std::string& mod, const std::string& registry, const std::string& entry, const std::string& path,
         const ojson& value, std::string* why);
// Takes the owner's registry edit of that path off (it had one: true).
bool reset(KilnOwner owner, const std::string& registry, const std::string& entry, const std::string& path);

// A Kiln field of registry, named by Kiln, as the owner's registry edit (review of G4: GearStats' typed keys for a mod built for the
// Gate, items.power, items.armor.<kind> and items.socket: formulas or members Kiln reads another way, which no member path a mod
// writes is one to one). value: Kiln's value or op. false + *why: the registry refused it (nothing of it applies).
bool set_field(KilnOwner owner, const std::string& mod, const std::string& registry, const std::string& entry, const std::string& field,
               const ojson& value, std::string* why);
// Takes the owner's edits of these Kiln fields of that entry off; how many it had.
size_t reset_fields(KilnOwner owner, const std::string& registry, const std::string& entry, const std::vector<std::string>& fields);

// A pack document the owner's code applies (Content.Apply, block rules): every items / recipes / loot rule value a Kiln field
// maps one to one becomes the owner's registry edit (one turn for the document); *rest: the document without them, what the
// old code band applies; *edits: how many became edits; *kept: the values that stay, one line each.
void apply(KilnOwner owner, const std::string& mod, const ojson& doc, ojson* rest, size_t* edits, std::vector<std::string>* kept);

// Before kiln.content's or kiln.gamedata's entry point takes the store's lock: when the owner's mod is built for the Gate and the
// registry's base waits for a first use, it is prepared here, without the lock (review4 NS1). Nothing otherwise.
void ready(KilnOwner owner);

// The owner is gone (revoke_owner, an unload): its bookkeeping goes (the live change goes with the owner).
void forget(KilnOwner owner);

}  // namespace kc::codefront
