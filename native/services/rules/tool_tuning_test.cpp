// SPDX-License-Identifier: MIT
// Host checks of kiln.rules' tool tuning math (tool_tuning.h): which edits scale, by what, the dig's damage coupling,
// the refusals that leave an impact as the game's, the native hold of the factors and mine-any's hardness order.
// Test vectors: the Terraforming native as tools/impact/data/natives.json and types.json describe it (server 27094742's
// values; the real ones come from sigdb and kiln.types at run time).
#include "tool_tuning.h"

#include <cmath>
#include <cstdio>
#include <vector>

namespace {
int failures = 0;
void check(bool ok, const char* text) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", text);
    if (!ok) ++failures;
}

namespace tt = kiln_tool_tuning;

tt::Layout layout() {
    tt::Layout l;
    l.ok = true;
    l.root = 0, l.kind = 2, l.damage = 3, l.range = 5, l.range_flatten = 7;
    l.kind_size = 1;
    l.remove = 0, l.flatten = 2, l.flatten_horizontal = 3, l.overgrowth_add = 4, l.overgrowth_remove = 5, l.decay_add = 6,
    l.decay_remove = 7;
    l.damage_size = 20, l.damage_fields = 5;
    for (uint16_t i = 0; i < 5; ++i) l.damage_at[i] = uint16_t(i * 4);
    return l;
}

// A program's instance data with the native's nine arguments bound to their own variables.
struct Call {
    tt::Impact in;
    std::vector<uint8_t> data = std::vector<uint8_t>(128, 0);
    Call(uint8_t kind, float range, float range_flatten = 0.0f, bool bind_flatten = false) {
        in.argc = 9;
        bind(0, tt::kEntityType, 4, 0);
        bind(1, 0x9493a8c5u, 56, 64);  // WorldTransform (not read)
        bind(2, tt::kKindType, 1, 4);
        bind(3, tt::kDamageType, 20, 8);
        bind(5, tt::kFloatType, 4, 28);
        if (bind_flatten) bind(7, tt::kFloatType, 4, 32);
        bind(8, tt::kFloatType, 4, 36);  // specialAbilityGain
        const uint32_t player = 7;
        std::memcpy(&data[0], &player, 4);
        data[4] = kind;
        const int32_t damage[5] = {100, 80, 60, 0, -5};
        std::memcpy(&data[8], damage, sizeof damage);
        std::memcpy(&data[28], &range, 4);
        std::memcpy(&data[32], &range_flatten, 4);
        const float gain = 1.0f;
        std::memcpy(&data[36], &gain, 4);
    }
    void bind(uint32_t at, uint32_t type, uint16_t size, uint16_t offset) { in.arg[at] = {true, type, size, offset}; }
    float f(size_t at) const {
        float v;
        std::memcpy(&v, &data[at], 4);
        return v;
    }
    int32_t i(size_t at) const {
        int32_t v;
        std::memcpy(&v, &data[at], 4);
        return v;
    }
    tt::Scaled scale(const tt::Layout& l, float f) {
        return tt::scale(l, in, data.data(), data.size(), tt::tool(l, in, data.data(), data.size()), f);
    }
};
}  // namespace

int main() {
    const tt::Layout l = layout();
    check(tt::kEntityType == 0x737c8f86u && tt::kKindType == 0x4835c9e9u && tt::kDamageType == 0xc4b5300bu &&
              tt::kFloatType == 0xe89f7410u,
          "the impact type ids are the game's (tools/impact/data/types.json)");
    {
        Call c(0, 1.5f);
        check(tt::root(l, c.in, c.data.data(), c.data.size()) == 7, "the acting entity is the root argument");
        check(tt::tool(l, c.in, c.data.data(), c.data.size()) == tt::Tool::Dig, "Remove is the dig");
        check(c.scale(l, 2.0f) == tt::Scaled::Ok && c.f(28) == 3.0f, "the dig's radius is scaled");
        check(c.i(8) == 800 && c.i(12) == 640 && c.i(16) == 480, "its damage by the factor cubed (the sphere's volume)");
        check(c.i(20) == 0 && c.i(24) == -5, "a category the tool does not damage stays so");
        check(c.f(36) == 1.0f, "other float arguments are untouched");
    }
    {
        Call c(0, 1.5f);
        c.scale(l, 0.25f);
        check(c.f(28) == 0.375f && c.i(8) == 2 && c.i(12) == 1 && c.i(16) == 1, "a smaller dig keeps at least 1 damage");
        check(tt::scale_damage(INT32_MAX / 2, 64.0) == INT32_MAX, "a damage over INT32_MAX saturates");
        check(tt::scale_damage(0, 64.0) == 0 && tt::scale_damage(-3, 64.0) == -3, "0 and negative damage are left");
    }
    {
        Call c(2, 3.0f, 4.0f, true);
        check(c.scale(l, 3.0f) == tt::Scaled::Ok && c.f(28) == 9.0f && c.f(32) == 12.0f && c.i(8) == 100,
              "the rake scales both radii (the game picks the flatten one when bound), never the damage");
        Call one(3, 3.0f, 0.0f, false);
        check(one.scale(l, 2.0f) == tt::Scaled::Ok && one.f(28) == 6.0f, "FlattenHorizontal without a flatten radius");
        Call twice(2, 3.0f);
        twice.bind(7, tt::kFloatType, 4, 28);  // the program binds one variable as both radii
        check(twice.scale(l, 2.0f) == tt::Scaled::Ok && twice.f(28) == 6.0f, "one variable bound twice is scaled once");
    }
    for (uint8_t k : {4, 5, 6, 7}) {
        Call c(k, 2.0f);
        const tt::Tool t = tt::tool(l, c.in, c.data.data(), c.data.size());
        check(t == (k < 6 ? tt::Tool::Overgrowth : tt::Tool::Decay), "overgrowth and decay kinds are told apart");
        check(c.scale(l, 4.0f) == tt::Scaled::Ok && c.f(28) == 8.0f && c.i(8) == 100,
              "overgrowth and decay scale the radius only");
    }
    {
        Call add(1, 2.0f), marker(0xff, 2.0f), unknown(9, 2.0f);
        check(tt::tool(l, add.in, add.data.data(), add.data.size()) == tt::Tool::None &&
                  add.scale(l, 4.0f) == tt::Scaled::Same && add.f(28) == 2.0f,
              "Add (placing terrain) is never scaled");
        check(marker.scale(l, 4.0f) == tt::Scaled::Same && marker.f(28) == 2.0f,
              "a Kiln tool family's marker is never scaled (its stroke checks its own radius)");
        check(unknown.scale(l, 4.0f) == tt::Scaled::Same, "a kind this build does not name is left");
        Call same(0, 2.0f);
        check(same.scale(l, 1.0f) == tt::Scaled::Same && same.i(8) == 100, "factor 1 changes nothing");
    }
    {
        Call c(0, 2.0f);
        c.bind(5, 0x9859f31eu, 4, 28);  // a sint32 where the radius should be
        check(c.scale(l, 2.0f) == tt::Scaled::Layout && c.f(28) == 2.0f, "a radius of another type is refused");
        Call d(0, 2.0f);
        d.bind(3, tt::kDamageType, 16, 8);
        check(d.scale(l, 2.0f) == tt::Scaled::Layout && d.i(8) == 100, "a damage setup of another size is refused");
        Call o(0, 2.0f);
        o.bind(5, tt::kFloatType, 4, 126);
        check(o.scale(l, 2.0f) == tt::Scaled::Layout, "a variable past the instance data is refused");
        Call u(0, 2.0f);
        u.in.arg[5].present = false;
        check(u.scale(l, 2.0f) == tt::Scaled::Layout, "an unbound radius is refused");
        Call k(0, 2.0f);
        k.bind(2, tt::kKindType, 2, 4);
        check(tt::tool(l, k.in, k.data.data(), k.data.size()) == tt::Tool::None, "a kind of another size is no edit");
        Call short_args(0, 2.0f);
        short_args.in.argc = 5;
        check(short_args.scale(l, 2.0f) == tt::Scaled::Layout, "a call with fewer arguments than the radius's place is refused");
        tt::Layout off = l;
        off.ok = false;
        Call n(0, 2.0f);
        check(tt::tool(off, n.in, n.data.data(), n.data.size()) == tt::Tool::None && tt::root(off, n.in, n.data.data(), 128) == 0,
              "an unresolved layout reads nothing");
    }
    {
        Call c(0, 2.0f);
        c.bind(8, tt::kFloatType, 4, 28);  // another argument reads the radius's variable
        check(c.scale(l, 2.0f) == tt::Scaled::Aliased && c.f(28) == 2.0f, "a radius another argument also reads is refused");
        Call d(0, 2.0f);
        d.bind(8, tt::kFloatType, 4, 12);  // inside the damage setup
        check(d.scale(l, 2.0f) == tt::Scaled::Aliased && d.i(12) == 80, "a damage setup another argument reads is refused");
        Call z(0, 0.0f), nan(0, NAN);
        check(z.scale(l, 2.0f) == tt::Scaled::Range && z.i(8) == 100, "a radius of 0 is left (nothing to scale)");
        check(nan.scale(l, 2.0f) == tt::Scaled::Range, "a radius that is not finite is left");
    }
    {
        const float given[] = {NAN, INFINITY, -1.0f, 0.0f, 0.1f, 0.25f, 1.0f, 3.0f, 4.0f, 9.0f};
        const float kept[] = {1.0f, 1.0f, 1.0f, 1.0f, 0.25f, 0.25f, 1.0f, 3.0f, 4.0f, 4.0f};
        bool all = true;
        for (int i = 0; i < 10; ++i) all = all && tt::clean(given[i]) == kept[i];
        check(all, "factors are held natively: not finite or not above 0 = the game's, else 0.25..4");
        KilnRulesPlayer r{};
        r.dig_radius = 2, r.rake_radius = 3, r.overgrowth_radius = 1, r.decay_radius = 0.5f;
        check(tt::factor(r, tt::Tool::Dig) == 2 && tt::factor(r, tt::Tool::Rake) == 3 && tt::factor(r, tt::Tool::Overgrowth) == 1 &&
                  tt::factor(r, tt::Tool::Decay) == 0.5f && tt::factor(r, tt::Tool::None) == 1,
              "each kind has its factor");
        check(tt::any_radius(r), "a rule set with a factor other than 1 asks for tuning");
    }
    {
        tt::Hardness h;
        h.ok = true;
        for (int i = 0; i < 5; ++i) h.breakable[i] = i;
        h.unbreakable = 5;
        uint8_t out[8];
        const int n = tt::softer(h, 5, out, 8);
        check(n == 5 && out[0] == 4 && out[4] == 0, "Unbreakable asks VeryHard first, then each softer category");
        check(tt::softer(h, 3, out, 8) == 3 && out[0] == 2 && out[2] == 0, "a breakable category asks the softer ones");
        check(tt::softer(h, 0, out, 8) == 0, "nothing is softer than Soft");
        check(tt::softer(h, 6, out, 8) == 0, "a value this build does not name is left (nothing guessed)");
        tt::Hardness renumbered = h;  // a build that inserts a category: the names decide, not the numbers
        renumbered.breakable[4] = 6, renumbered.unbreakable = 7;
        check(tt::softer(renumbered, 7, out, 8) == 5 && out[0] == 6 && out[1] == 3, "the order follows the names");
        tt::Hardness none;
        check(tt::softer(none, 5, out, 8) == 0, "without kiln.types' names nothing is asked");
    }
    {
        // reach (review of K10, work-49's decision): a scaled hit never reaches a base its point is outside of
        constexpr int64_t M = int64_t(1) << 32;  // one metre in the build zones' 32.32 fixed point
        const int64_t hit[3] = {10 * M, 5 * M, 10 * M};
        int64_t lo[3], hi[3];
        check(tt::reach_bounds(hit, 2.0, lo, hi) && lo[0] < 8 * M && lo[0] >= 8 * M - 2 && hi[1] > 7 * M && hi[1] <= 7 * M + 2,
              "the larger hit's bounds hold its sphere, widened outward by at most a step");
        check(!tt::reach_bounds(hit, 0.0, lo, hi) && !tt::reach_bounds(hit, -1.0, lo, hi) && !tt::reach_bounds(hit, NAN, lo, hi) &&
                  !tt::reach_bounds(hit, 1e30, lo, hi),
              "a radius that is not a finite positive number, or too large, has no bounds");
        const int64_t edge[3] = {INT64_MAX - M, 0, 0};
        check(!tt::reach_bounds(edge, 2.0, lo, hi), "bounds that would overflow are refused");
        tt::reach_bounds(hit, 2.0, lo, hi);
        auto box = [&](int64_t x0, int64_t x1, uint8_t shape = 0) {
            tt::BaseBox b{{x0 * M, 0, 0}, {x1 * M, 20 * M, 20 * M}, shape};
            return tt::base_reach(hit, lo, hi, b);
        };
        check(box(20, 30) == tt::Reach::Ok, "a base the sphere does not reach is no concern");
        check(box(11, 30) == tt::Reach::Base, "a base the larger hit reaches from outside it holds the scaling");
        check(box(12, 30) == tt::Reach::Base, "touching its lower face counts");
        check(box(0, 8) == tt::Reach::Base, "its upper face: the sphere's bound is past the exclusive end (fail closed)");
        check(box(0, 7) == tt::Reach::Ok, "a base ending before the sphere is no concern");
        check(box(0, 11) == tt::Reach::Ok, "a base holding the hit's point: the game's own check at the point decides");
        check(box(10, 30) == tt::Reach::Ok, "the point on its inclusive lower bound is inside");
        check(box(0, 10) == tt::Reach::Base, "the point on its exclusive upper bound is outside");
        check(box(20, 30, 1) == tt::Reach::Unknown, "a base shape this cannot test holds the scaling, wherever it is");
        check(box(30, 20) == tt::Reach::Unknown, "an unordered base box holds the scaling");
        tt::Layout l = layout();
        l.transform = 1, l.transform_size = 56, l.position_at = 0;
        Call c(0, 2.0f);
        std::memcpy(&c.data[64], hit, sizeof hit);
        int64_t at[3]{};
        check(tt::position(l, c.in, c.data.data(), c.data.size(), at) && at[0] == hit[0] && at[2] == hit[2],
              "the hit's point is the transform argument's position");
        Call unbound(0, 2.0f);
        unbound.in.arg[1].present = false;
        check(!tt::position(l, unbound.in, unbound.data.data(), unbound.data.size(), at), "no transform: no point");
        Call wrong(0, 2.0f);
        wrong.in.arg[1].type = tt::kFloatType;
        check(!tt::position(l, wrong.in, wrong.data.data(), wrong.data.size(), at), "a transform of another type: no point");
        tt::Layout bad = l;
        bad.position_at = 40;
        check(!tt::position(bad, c.in, c.data.data(), c.data.size(), at), "a position past the transform's size: no point");
        float reached = 0;
        check(tt::scale(l, c.in, c.data.data(), c.data.size(), tt::Tool::Dig, 3.0f, &reached) == tt::Scaled::Ok && reached == 6.0f,
              "scale() says how far the larger hit reaches");
        Call rake(3, 2.0f, 5.0f, true);
        check(tt::scale(l, rake.in, rake.data.data(), rake.data.size(), tt::Tool::Rake, 2.0f, &reached) == tt::Scaled::Ok &&
                  reached == 10.0f,
              "the rake reaches as far as the larger of its two radii");
    }
    std::printf("tool tuning math: %d failure(s)\n", failures);
    return failures ? 1 : 0;
}
