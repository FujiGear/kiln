// SPDX-License-Identifier: MIT
// kiln.settings: the game's own range of each setting, the values a setting can store, and the bounds Kiln widens for the values
// mods set outside that range (docs/kiln/services/settings.md, "No limits for mods"; docs/re/settings.md section 8).
//
// The game keeps a world's own (Custom) settings inside keen::GameSettingsPresetsResource's bounds when it reads them at start,
// and those bounds are Kiln's `difficulty` registry (difficulty.<setting>.min / .max, restart fields). Since 0.2.0-dev.32 (owner
// 2026-11-27: "no limits for mods, allow them to break things") kiln.settings refuses a mod's value only where the value's kind or
// its storage needs it, never for its range: Min/Max report the game's own range, a flag says when a value is outside it, and a
// value a mod sets outside it is kept past a restart by a layer of that mod's in the difficulty registry (kiln/state/
// settings-bounds.json, which Kiln.Host submits at the next start for the mods that are still installed). The server readme's
// range table (catalog.cpp) is the fallback where the registry cannot say.
//
// Pure (no Windows, no Kiln service; Kiln's result codes only): host-tested by tests/bounds_test.sh.
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "kiln_api.h"
#include "services/kiln_settings.h"

namespace kset {

// The source of the difficulty layers Kiln makes for the values mods set (registry.json's writer "source"); a writer with it is
// not part of the game's own range.
inline constexpr const char* kLayerSource = "kiln.settings";

// One setting's bounds as the registry resolved them, in the registry's own units (factors and whole numbers as they are,
// durations in seconds): min/max what the game keeps at this start (registry.json's "result") with the writer that decided it
// ("winner"; empty: none named), game_min/game_max the same without kiln.settings' own layers (the last other writer's value,
// else the base): the game's own range, as the game and the other mods' edits make it.
struct RegistryBound {
    std::optional<double> min, max;
    std::string min_by, max_by;
    std::optional<double> game_min, game_max;
};

// The difficulty bounds in the body of state/registry.json (kiln.registry's report_json; schema/state-registry.schema.json
// "fields"): every row of registry "difficulty", entry "game:difficulty", field "<setting>.min" or "<setting>.max" whose
// result is a number, by setting name in lower case. A row for a raw path, a row without a numeric result and text that is
// not a report give nothing. registry.json lists the fields some writer touched only: an untouched field is read from the
// registry (kiln.settings: read, VIEW_RESOLVED).
std::map<std::string, RegistryBound> registry_bounds(const std::string& report);

// The widened bounds of this start that a later writer overrode (registry.json's rows: a layer of kiln.settings for a mod's value,
// then another writer whose result no longer keeps it: a max below the layer's, a min above it; later wins, as for any registry
// edit): one line each, "<field>: <mod>'s <value>, then <winner>'s <result>" (registry units). kiln.settings names them at the
// start: the game takes those mods' values back to the result.
std::vector<std::string> overridden_widenings(const std::string& report);

// The range for a setting of `kind` (KILN_SETTING_FLOAT, _INT or _DURATION) whose fallback range is cat_min..cat_max (the
// readme's table; durations in nanoseconds): each bound the registry gives in place of the fallback's (durations converted
// from seconds). Where the two cross (a registry max below the fallback's min, or a registry min above its max) the
// registry's bound decides: the range shrinks to it. b may be null (no registry bound). game: the game's own bounds
// (game_min/game_max, else min/max); otherwise what the game keeps at this start (min/max).
void effective_range(uint32_t kind, double cat_min, double cat_max, const RegistryBound* b, double* lo, double* hi, bool game = false);

// FLOAT's auxiliary integer: truncate when representable, saturate outside int64, 0 for non-finite input. Never
// restrict the actual float value: the game's float32 holds much more than int64 can mirror.
int64_t float_integer(double value);

// What a setting of `kind` can store, without a range: a number for a number (a finite one that a float32 holds, for a factor:
// enshrouded_server.json and the registry's bounds are JSON, which has no NaN or infinity), a whole number for a whole number
// or a duration (one that fits the field's `width` bytes, signed or not, for KILN_SETTING_INT; any 64-bit nanosecond count
// for a duration; given as a double, a whole one inside the 64-bit count), on or off for a switch. KILN_SETTING_ENUM is checked
// by the caller against the option list (*out set to the value). false + *why (the setting's name first) when it cannot be
// stored. kiln-set's Admin.changeSettings checks a SET mod's value with it too (SET-NOLIMITS), before it queues the change.
bool storable(const std::string& name, uint32_t kind, uint32_t width, bool is_signed, const KilnSettingValue& in, KilnSettingValue* out,
              std::string* why);

// A numeric value outside lo..hi (factors with the 1e-6 slack of the float32 they are; durations in ns).
bool outside(uint32_t kind, double lo, double hi, const KilnSettingValue& v);

// The bound Kiln widens so that the game keeps `v` (outside lo..hi, the game's range) at the next start: "<setting>.max"
// raised to at least the value, or "<setting>.min" lowered to at most it, in the registry's units (durations in seconds).
// Nothing for a value inside the range.
struct Widening {
    std::string field;  // "enemyDamageFactor.max"
    double value = 0;   // the registry's units
    bool raise = true;  // .max raised to at least value; false: .min lowered to at most value
};
std::optional<Widening> widening(const std::string& setting, uint32_t kind, double lo, double hi, const KilnSettingValue& v);

// kiln/state/settings-bounds.json: per mod id, the widened bounds ("<setting>.max" / "<setting>.min" -> value, the registry's
// units). Format 1: {"format": 1, "about": "...", "mods": {"<mod>": {"enemyDamageFactor.max": 8}}}; since SET-NOLIMITS also
// "set": {"<SET mod's folder>": {...}} when a SET mod has one (below). A Store's key is store_key's: a Kiln mod's id, or
// "kiln-set/<folder>" for a SET mod (the file has it in "set" under the folder); since G5b "emf:<package>" for an EMF package
// (the file has it in "emf" under the package).
using Store = std::map<std::string, std::map<std::string, double>>;
Store parse_store(const std::string& text);
// The store in `text`, or nothing when the text is not a format-1 store (cut short, edited by hand, or a newer Kiln's format):
// kiln.settings keeps such a file aside rather than write over it, Kiln.Host says why no bound is widened at that start.
std::optional<Store> read_store(const std::string& text);
std::string store_json(const Store& store);
// The mod's widening for one setting after it set a value: w (nothing: the value is inside the game's range, the mod's widening
// of that setting goes). true when the store changed.
bool note(Store& store, const std::string& mod, const std::string& setting, const std::optional<Widening>& w);
// The same after the mod's Reset of the setting (back to the world's own value): a widening the mod already has follows the
// value; a mod with none gets none (the world's own value may be outside the range only through another mod's widening).
bool note_reset(Store& store, const std::string& mod, const std::string& setting, const std::optional<Widening>& w);

// ---- SET mods (SET-NOLIMITS, owner 2026-11-27: "Yes, no limits", as for Kiln and EMF mods; docs/kiln/set.md)
// kiln-set runs each SET Lua mod (a folder of shrouded_engine_tweaks/mods) under an owner of its own, "kiln-set/<folder>". A value
// such a mod sets outside the game's range is kept for that mod as a Kiln mod's is: in the store under "kiln-set/<folder in lower
// case>" (the file's "set" section, by folder), and kiln-set submits it at the next start, before the registry's stage, as that
// mod's layer (set_layers). Kiln.Host submits only the Kiln mods' ("mods") and reads nothing else.
inline constexpr const char* kSetOwnerPrefix = "kiln-set/";

// The store's key for an owner, by the id the core keeps for it (kiln.internal.owners owner_id), in lower case: a Kiln mod's
// ("mod:<manifest id>", Kiln.Host's) its manifest id; a SET mod's ("set:<folder>", kiln-set's Gate sub-owner since G5b, or an
// older kiln-set's "kiln-set/<folder>") "kiln-set/<folder>"; an EMF package's ("emf:<package>", kiln-emf's Gate sub-owner, G5b)
// "emf:<package>"; "" for any other owner (a plugin, a native mod, another loader's package, the core): its value is set as
// well, and the game takes it back into its range at the next start.
std::string store_key(const std::string& owner_id);

// ---- EMF packages (G5b; owner 11-28: "EMF and SET mods get no limits" as Kiln mods): kiln-emf runs each EMF package under its
// Gate sub-owner "emf:<package>". A value it sets outside the game's range (EMF world_setting_set, with or without
// EMF_WS_PERSIST) is kept for it in the store under "emf:<package>" (the file's "emf" section, by package), and kiln-emf submits
// it at the next start, before the registry's stage, as the package's layer kiln-emf.<package> (emf_layers): a value a hosted
// Settings.Save() kept is then not clamped when the world loads.
inline constexpr const char* kEmfOwnerPrefix = "emf:";

// The store's key of a mod as kiln.gate names it (its Gate mod id: a Kiln mod's manifest id, "emf:<package>", "set:<folder>",
// "kiln-set/<folder>"), in lower case; "" for Kiln's own services ("kiln.<service>") and every other loader's package.
std::string store_key_of_mod(const std::string& gate_mod);
// A mod's value of `setting` was removed by kiln.gate (its owner went: reverted at once, or at a world's load for a mod that is
// not installed any more; the Gate names the removed mod): its widening of that setting goes too (review of G9: the revert
// writes with no owner, so follow() could not drop it). true when the store changed.
bool note_removed(Store& store, const std::string& gate_mod, const std::string& setting);

// The registry's mod id of a SET mod's layer (kiln_registry.h "Mods": a-z, 0-9, '.', '_', '-', at most 64): "kiln-set." + the
// folder in lower case where that is one; else the folder with every other byte as '_', cut to fit, and "-" + the FNV-1a hash of
// the folder in lower case (8 hex digits), so two folders never share a layer.
std::string set_layer_mod(const std::string& folder);

// A SET mod's layer at a start: one IR batch (schema/registry-ir.schema.json) of its widened bounds, as Kiln.Host makes a Kiln
// mod's (managed/Kiln.Host/SettingsBounds.cs): stage final, source kLayerSource, a raised max {"min": v, "raiseOnly": true} (never
// below what the layers under it give), a lowered min {"max": v, "lowerOnly": true}.
struct SetLayer {
    std::string folder;  // as `installed` names it
    std::string mod;     // set_layer_mod(folder): the batch's "mod" (kiln-set submits it under an owner "settings:<mod>")
    std::string ir;
    std::string fields;  // "enemyDamageFactor.max >= 8, ..." for kiln.log
};
// The layers of the SET mods in `installed` (kiln-set's mod folders at this start) that have widened bounds in the store, in that
// order, one per mod (folders compared without case); *absent (may be NULL): the store's SET mods that are not installed (their
// folders in lower case), for kiln.log. A SET mod that is not installed at a start gets no layer: removing it removes its bounds.
std::vector<SetLayer> set_layers(const Store& store, const std::vector<std::string>& installed, std::vector<std::string>* absent);

// The registry's mod id of an EMF package's layer: "kiln-emf." + the package id (EMF ids are a-z, 0-9, '_', '.', '-', at most
// 48 bytes, so they always fit; anything else as set_layer_mod does).
std::string emf_layer_mod(const std::string& package);
// The layers of the EMF packages in `installed` (kiln-emf's packages at this start) that have widened bounds in the store, as
// set_layers does for SET mods (SetLayer.folder: the package id; kiln-emf submits each under an owner "settings:<mod>").
std::vector<SetLayer> emf_layers(const Store& store, const std::vector<std::string>& installed, std::vector<std::string>* absent);

// A value of a setting of `kind` the settings block may plausibly hold at a start (try_init's layout check, before kiln.settings
// writes anything): a number inside generous fixed bounds, or inside what the game keeps at this start (kept_min..kept_max:
// the game's range with Kiln's layers for mods' values; the game takes a world's value into it when it reads the settings);
// max: the game's own max. Not how far the registry's bound field reaches (that is no evidence of the layout, and with bounds that
// reach their type's own limit it would let any float through). Durations in ns. Kinds other than FLOAT and DURATION: true (the caller checks switches and
// options).
bool plausible_number(uint32_t kind, double kept_min, double kept_max, double max, const KilnSettingValue& v);

// What kiln.settings does about the registry's difficulty bounds at a step (apply_registry_bounds: on the tick thread, at each
// step until it read them). Since 0.2.0-dev.32.17 it never waits there for the registry's values (kiln_registry.h
// KILN_REGISTRY_STATUS_PREPARING: a read on the tick is refused while they are prepared on Kiln's worker, and that refused read
// is what asks for them). `status_ok`: kiln.registry's status answered; `phase`, `flags`: its KilnRegistryStatus; `asked`: an
// earlier step's read was refused while they were being prepared.
enum class BoundsStep {
    Wait,  // ask again at a later step: the stage has not ended, or the values asked for are still being prepared
    Read,  // read the bounds now (the readme's and the schema's ranges stand until they are read)
    Skip,  // the registry cannot say (no status): the readme's ranges stand for good
};
BoundsStep registry_bounds_step(bool status_ok, uint32_t phase, uint32_t flags, bool asked);
// After a step's reads: true when a mapped field answered UNAVAILABLE and the registry still answers status. A failed
// preparation also clears PREPARING: that is not proof that a mapped field's defaults are final. Unmapped fields do
// not count as `refused`; settings checks field_info so they never keep a start waiting for preparation.
bool wait_for_prepared(bool refused, bool status_ok, uint32_t flags, bool asked);

// A field's range in kiln.registry's schema_json ({"registries": {"difficulty": {"fields": {"<field>": {"min", "max"}}}}}).
bool schema_range(const std::string& schema, const std::string& registry, const std::string& field, double* lo, double* hi);

// The whole text of a Kiln reading member (kiln.registry report_json): `fn(buf, cap, &len)` copies at most cap - 1 bytes and
// answers KILN_ERR_BUFFER_TOO_SMALL with the whole length when the text did not fit; buf may be NULL with cap 0 (a size query);
// the text can grow between two calls. false + *rc: not read (the member's error, or it kept growing).
bool read_all(const std::function<KilnResult(char* buf, size_t cap, size_t* len)>& fn, std::string* out, KilnResult* rc);

}  // namespace kset
