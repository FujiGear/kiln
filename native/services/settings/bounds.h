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
// units). Format 1: {"format": 1, "about": "...", "mods": {"<mod>": {"enemyDamageFactor.max": 8}}}.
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

// A value of a setting of `kind` the settings block may plausibly hold at a start (try_init's layout check, before kiln.settings
// writes anything): a number inside generous fixed bounds, or inside what the game keeps at this start (kept_min..kept_max:
// the game's range with Kiln's layers for mods' values; the game takes a world's value into it when it reads the settings);
// max: the game's own max. Not how far the registry's bound field reaches (that is no evidence of the layout, and with bounds that
// reach their type's own limit it would let any float through). Durations in ns. Kinds other than FLOAT and DURATION: true (the caller checks switches and
// options).
bool plausible_number(uint32_t kind, double kept_min, double kept_max, double max, const KilnSettingValue& v);

// A field's range in kiln.registry's schema_json ({"registries": {"difficulty": {"fields": {"<field>": {"min", "max"}}}}}).
bool schema_range(const std::string& schema, const std::string& registry, const std::string& field, double* lo, double* hi);

// The whole text of a Kiln reading member (kiln.registry report_json): `fn(buf, cap, &len)` copies at most cap - 1 bytes and
// answers KILN_ERR_BUFFER_TOO_SMALL with the whole length when the text did not fit; buf may be NULL with cap 0 (a size query);
// the text can grow between two calls. false + *rc: not read (the member's error, or it kept growing).
bool read_all(const std::function<KilnResult(char* buf, size_t cap, size_t* len)>& fn, std::string* out, KilnResult* rc);

}  // namespace kset
