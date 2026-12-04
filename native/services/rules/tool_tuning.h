// SPDX-License-Identifier: MIT
// kiln.rules' tool tuning (since 0.2.0-dev.32.16; features rules.tool_radius and rules.mine_any; docs/re/rules.md 4.1,
// docs/kiln/services/rules.md "Tool tuning"): the pure part, host-tested (tool_tuning_test.cpp). tuning.cpp reads the
// game's memory under a guard into the owned copies these functions take; nothing here touches game memory.
//
//  - radius: the Terraforming native (TerraformImpact) takes its edit's kind (keen::TerraformingType), a damage setup
//    (keen::ds::impact::DamageTerraformingSetup: one sint32 per hardness category) and its radii as float32 arguments.
//    For the acting player's rules the radius the kind reads is scaled: Remove (the pickaxe) by dig_radius, its damage
//    by dig_radius^3 (the sphere's volume: a hit digs the larger sphere about as deep as the game's); Flatten and
//    FlattenHorizontal (the rake) by rake_radius (both radius arguments: the game picks the flatten one when the program
//    binds it); OvergrowthAdd/Remove by overgrowth_radius; DecayAdd/Remove by decay_radius. Add and any other value
//    (Kiln tool families' own marker among them) are never scaled.
//  - mine any: the terrain damage function refuses a material's hardness (Unbreakable) or answers no damage for the
//    tool's setup; the categories to ask instead are the softer ones, hardest first.
//
// Where each argument sits in the native's argument list comes from sigdb (rules/terraform.arg_*), the enum values and
// the damage setup's fields from kiln.types by name, and an argument is used only when its impact variable has the
// type the native declares (the impact type id: FNV-1a-32 of the type's impact name, as the game's programs store it)
// and the size kiln.types gives. Anything else leaves the impact as the game's.
#pragma once
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "services/kiln_rules.h"

namespace kiln_tool_tuning {

// FNV-1a-32 of an impact type name: the type id the game's programs store (kab::fnv1a, abilities/engine.h)
constexpr uint32_t impact_id(const char* s) {
    uint32_t h = 0x811c9dc5u;
    for (; *s; ++s) h = (h ^ static_cast<uint8_t>(*s)) * 0x01000193u;
    return h;
}

// The radius factors are held to these natively, whoever calls (Kiln.Rules: PlayerRules.ToolRadiusLimit).
constexpr float kMinRadius = 0.25f;
constexpr float kMaxRadius = 4.0f;
// The most arguments read from one native call (the Terraforming native has 9).
constexpr uint32_t kMaxArgs = 16;

// Impact type ids of the Terraforming native's arguments (tools/impact/data/natives.json "terraforming"): names, hashed
// as the game hashes them (tools/impact/data/types.json: hash = FNV-1a-32 of the impact name).
constexpr uint32_t kEntityType = impact_id("ecs.EntityId");
constexpr uint32_t kKindType = impact_id("TerraformingType");
constexpr uint32_t kDamageType = impact_id("impact.DamageTerraformingSetup");
constexpr uint32_t kFloatType = impact_id("float32");
constexpr uint32_t kTransformType = impact_id("WorldTransform");

// One argument's impact variable, as copied from the program's layout (kab::ImpactVariable's type, size, offset).
struct Var {
    bool present = false;  // the argument is bound (handle not 0) and its variable index is inside the layout
    uint32_t type = 0;
    uint16_t size = 0;
    uint16_t offset = 0;
};

// One Terraforming call's arguments, in the native's order.
struct Impact {
    Var arg[kMaxArgs];
    uint32_t argc = 0;
};

// What this build says about the native (resolved once before the hook goes in).
struct Layout {
    bool ok = false;
    // positions in the argument list (sigdb rules/terraform.arg_*)
    uint32_t root = 0, kind = 0, damage = 0, range = 0, range_flatten = 0;
    // keen::TerraformingType: its size and the values of its names (-1: not on this build)
    uint16_t kind_size = 0;
    int64_t remove = -1, flatten = -1, flatten_horizontal = -1, overgrowth_add = -1, overgrowth_remove = -1,
            decay_add = -1, decay_remove = -1;
    // keen::ds::impact::DamageTerraformingSetup: its size and its damage fields (sint32 each)
    uint16_t damage_size = 0;
    uint32_t damage_fields = 0;
    uint16_t damage_at[8]{};
    // the hit's point (the reach check): the transform argument's place (sigdb rules/terraform.arg_transform), and
    // keen::WorldTransform's size and its position field (three 32.32 fixed-point sint64, kiln.types)
    uint32_t transform = 0;
    uint16_t transform_size = 0, position_at = 0;
};

enum class Tool : uint8_t { None, Dig, Rake, Overgrowth, Decay };

// A factor as kiln.rules holds it: not finite or not above 0 = the game's (1); else within kMinRadius..kMaxRadius.
inline float clean(float v) {
    if (!std::isfinite(v) || v <= 0.0f) return 1.0f;
    return v < kMinRadius ? kMinRadius : v > kMaxRadius ? kMaxRadius : v;
}

inline float factor(const KilnRulesPlayer& r, Tool t) {
    switch (t) {
        case Tool::Dig: return r.dig_radius;
        case Tool::Rake: return r.rake_radius;
        case Tool::Overgrowth: return r.overgrowth_radius;
        case Tool::Decay: return r.decay_radius;
        default: return 1.0f;
    }
}

inline bool any_radius(const KilnRulesPlayer& r) {
    return r.dig_radius != 1.0f || r.rake_radius != 1.0f || r.overgrowth_radius != 1.0f || r.decay_radius != 1.0f;
}

// The argument at `at` when it is bound to a variable of `type` and `size` that lies inside the instance data.
inline const Var* arg(const Impact& in, uint32_t at, uint32_t type, uint16_t size, size_t data_size) {
    if (at >= in.argc || at >= kMaxArgs) return nullptr;
    const Var& v = in.arg[at];
    if (!v.present || v.type != type || v.size != size || size == 0 || size_t(v.offset) + size > data_size) return nullptr;
    return &v;
}

// The acting entity (the native's root argument): 0 when unbound or not an entity id.
inline uint32_t root(const Layout& l, const Impact& in, const uint8_t* data, size_t n) {
    const Var* v = l.ok ? arg(in, l.root, kEntityType, sizeof(uint32_t), n) : nullptr;
    if (!v || !data) return 0;
    uint32_t e = 0;
    std::memcpy(&e, data + v->offset, sizeof e);
    return e;
}

inline Tool tool_of(const Layout& l, int64_t kind) {
    if (kind < 0) return Tool::None;
    if (kind == l.remove) return Tool::Dig;
    if (kind == l.flatten || kind == l.flatten_horizontal) return Tool::Rake;
    if (kind == l.overgrowth_add || kind == l.overgrowth_remove) return Tool::Overgrowth;
    if (kind == l.decay_add || kind == l.decay_remove) return Tool::Decay;
    return Tool::None;  // Add, a value this build does not name, a Kiln tool family's marker
}

// The edit's kind, read as the little-endian unsigned integer of the enum's size.
inline Tool tool(const Layout& l, const Impact& in, const uint8_t* data, size_t n) {
    if (!l.ok || !data || l.kind_size == 0 || l.kind_size > 8) return Tool::None;
    const Var* v = arg(in, l.kind, kKindType, l.kind_size, n);
    if (!v) return Tool::None;
    uint64_t k = 0;
    for (uint16_t i = 0; i < l.kind_size; ++i) k |= uint64_t(data[v->offset + i]) << (8 * i);
    return tool_of(l, k > uint64_t(INT64_MAX) ? -1 : int64_t(k));
}

// v scaled by m: rounded, at most INT32_MAX; a positive damage stays at least 1 (a tool that damaged a category still
// does); 0 and negative values are left as they are.
inline int32_t scale_damage(int32_t v, double m) {
    if (v <= 0 || !std::isfinite(m) || m <= 0.0) return v;
    const double d = std::round(double(v) * m);
    if (d >= double(INT32_MAX)) return INT32_MAX;
    return d < 1.0 ? 1 : int32_t(d);
}

enum class Scaled : uint8_t {
    Ok,       // the radius (and the dig's damage) scaled
    Same,     // nothing to scale: factor 1, or not a kind tool tuning scales
    Layout,   // a needed argument is unbound or not of the native's type, size or place
    Aliased,  // a scaled variable overlaps another argument's: scaling it would change that argument too
    Range,    // the game's radius is not a finite positive number
    // the reach check (hk_tune, after a successful scale): the larger hit would go where the hit's own point could not
    Base,       // it would reach a base its point is outside of
    Zone,       // it would reach a Kiln zone (kiln.gameplay) that denies the player terraforming
    Unchecked,  // where it would reach could not be checked (no point, an unreadable or untestable base list): fail closed
};

namespace detail {
inline bool overlaps(const Var& a, const Var& b) {
    return a.offset < uint32_t(b.offset) + b.size && b.offset < uint32_t(a.offset) + a.size;
}
}  // namespace detail

// Scales the copy `data` (the instance data the native is about to read; n bytes) for an edit of tool `t` by factor f.
// `reached` (optional): the largest radius written, how far the larger hit reaches (the reach check's sphere).
inline Scaled scale(const Layout& l, const Impact& in, uint8_t* data, size_t n, Tool t, float f, float* reached = nullptr) {
    if (t == Tool::None || !std::isfinite(f) || f == 1.0f) return Scaled::Same;
    if (!l.ok || !data) return Scaled::Layout;
    // the radius arguments the kind reads (the rake: the flatten radius too, when the program binds it)
    const Var* radii[2] = {arg(in, l.range, kFloatType, sizeof(float), n), nullptr};
    if (!radii[0]) return Scaled::Layout;
    bool flatten = false;  // the flatten radius argument is one of the scaled ones
    if (t == Tool::Rake && l.range_flatten < in.argc && l.range_flatten < kMaxArgs && in.arg[l.range_flatten].present) {
        radii[1] = arg(in, l.range_flatten, kFloatType, sizeof(float), n);
        if (!radii[1]) return Scaled::Layout;
        flatten = true;
        if (radii[1]->offset == radii[0]->offset) radii[1] = nullptr;  // one variable bound twice: scaled once
        else if (detail::overlaps(*radii[0], *radii[1])) return Scaled::Aliased;
    }
    const Var* damage = nullptr;
    if (t == Tool::Dig) {
        if (l.damage_fields == 0 || l.damage_fields > 8) return Scaled::Layout;
        damage = arg(in, l.damage, kDamageType, l.damage_size, n);
        if (!damage) return Scaled::Layout;
        for (uint32_t i = 0; i < l.damage_fields; ++i)
            if (uint32_t(l.damage_at[i]) + sizeof(int32_t) > l.damage_size) return Scaled::Layout;
        if (detail::overlaps(*damage, *radii[0])) return Scaled::Aliased;
    }
    // a value written must not be another argument's input too
    const Var* written[3] = {radii[0], radii[1], damage};
    for (uint32_t i = 0; i < in.argc && i < kMaxArgs; ++i) {
        const Var& o = in.arg[i];
        if (!o.present || i == l.range || (flatten && i == l.range_flatten) || (damage && i == l.damage)) continue;
        for (const Var* w : written)
            if (w && detail::overlaps(*w, o)) return Scaled::Aliased;
    }
    float r[2] = {0.0f, 0.0f};
    for (int i = 0; i < 2; ++i) {
        if (!radii[i]) continue;
        std::memcpy(&r[i], data + radii[i]->offset, sizeof(float));
        if (!std::isfinite(r[i]) || r[i] <= 0.0f) return Scaled::Range;
    }
    float most = 0.0f;
    for (int i = 0; i < 2; ++i) {
        if (!radii[i]) continue;
        const float v = r[i] * f;
        std::memcpy(data + radii[i]->offset, &v, sizeof v);
        most = v > most ? v : most;
    }
    if (reached) *reached = most;
    if (damage) {
        const double m = double(f) * double(f) * double(f);
        for (uint32_t i = 0; i < l.damage_fields; ++i) {
            int32_t d = 0;
            std::memcpy(&d, data + damage->offset + l.damage_at[i], sizeof d);
            d = scale_damage(d, m);
            std::memcpy(data + damage->offset + l.damage_at[i], &d, sizeof d);
        }
    }
    return Scaled::Ok;
}

// ---- reach: a scaled hit never reaches where the hit's own point could not ----
// The game decides a player's terraforming in a base by the hit's point (docs/re/building.md 1.3 "Bases"), and
// kiln.gameplay's zones by the same point. So the larger sphere may touch a base only when the point is inside that
// base, and no Kiln zone that denies the player terraforming at all. Anything this cannot decide holds the scaling.

// The hit's point: the transform argument's position (32.32 fixed point), when bound with the native's type and size.
inline bool position(const Layout& l, const Impact& in, const uint8_t* data, size_t n, int64_t out[3]) {
    if (!l.ok || !data || l.transform_size == 0 || uint32_t(l.position_at) + 3 * sizeof(int64_t) > l.transform_size) return false;
    const Var* v = arg(in, l.transform, kTransformType, l.transform_size, n);
    if (!v) return false;
    std::memcpy(out, data + v->offset + l.position_at, 3 * sizeof(int64_t));
    return true;
}

// The sphere (radius in metres around `hit`) as fixed-point bounds, widened outward to the next step: false when the
// radius is not a finite positive number or the bounds would not fit.
inline bool reach_bounds(const int64_t hit[3], double radius, int64_t lo[3], int64_t hi[3]) {
    if (!std::isfinite(radius) || radius <= 0.0) return false;
    const double r = std::ceil(std::ldexp(radius, 32)) + 1.0;
    if (!(r < 0x1p62)) return false;
    const int64_t f = int64_t(r);
    for (int a = 0; a < 3; ++a) {
        if (hit[a] < INT64_MIN + f || hit[a] > INT64_MAX - f) return false;
        lo[a] = hit[a] - f, hi[a] = hit[a] + f;
    }
    return true;
}

// A base list record as the reach check reads it: its box (lower bound inclusive, upper exclusive, as the build zones'
// altar boxes: altar_placement.h) and its shape (0: a box).
struct BaseBox {
    int64_t low[3], high[3];
    uint8_t shape;
};
enum class Reach : uint8_t { Ok, Base, Unknown };

// One base against the larger hit (its bounds lo..hi, both inclusive): Base when they meet and the hit's point is not
// inside the base; Unknown for a record this cannot test (another shape, an unordered box), wherever it is.
inline Reach base_reach(const int64_t hit[3], const int64_t lo[3], const int64_t hi[3], const BaseBox& b) {
    if (b.shape != 0) return Reach::Unknown;
    for (int a = 0; a < 3; ++a)
        if (b.low[a] > b.high[a]) return Reach::Unknown;
    for (int a = 0; a < 3; ++a)
        if (!(lo[a] < b.high[a] && hi[a] >= b.low[a])) return Reach::Ok;  // apart
    for (int a = 0; a < 3; ++a)
        if (hit[a] < b.low[a] || hit[a] >= b.high[a]) return Reach::Base;
    return Reach::Ok;
}

// ---- mine any ----

// The terrain damage function's result {u8 error; u32; float damage} (rules.dig's hook, docs/re/rules.md 4): true with
// the damage when the game computed one (error 0).
inline bool dealt(const uint8_t* r, float* d) {
    if (!r || r[0] != 0) return false;
    std::memcpy(d, r + 8, sizeof *d);
    return true;
}

// keen::HardnessCategory as this build names it: the breakable categories softest first, and Unbreakable.
struct Hardness {
    bool ok = false;
    int64_t breakable[5] = {-1, -1, -1, -1, -1};  // Soft, SlightlyHard, ModeratelyHard, Hard, VeryHard
    int64_t unbreakable = -1;
};

// The categories to ask instead of `h` after the game refused it or answered no damage, hardest first: below
// Unbreakable every breakable one, below a breakable one those softer than it. 0 when `h` is not a name this build has
// (nothing is guessed) or nothing is softer.
inline int softer(const Hardness& t, uint8_t h, uint8_t* out, int cap) {
    if (!t.ok || !out || cap <= 0) return 0;
    int from = -1;
    if (int64_t(h) == t.unbreakable) from = 5;
    for (int i = 0; i < 5 && from < 0; ++i)
        if (int64_t(h) == t.breakable[i]) from = i;
    if (from < 0) return 0;
    int n = 0;
    for (int i = from - 1; i >= 0 && n < cap; --i)
        if (t.breakable[i] >= 0 && t.breakable[i] <= 0xff) out[n++] = uint8_t(t.breakable[i]);
    return n;
}

}  // namespace kiln_tool_tuning
