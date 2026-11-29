// SPDX-License-Identifier: MIT
// kiln.content gamedata: a LifeTime for the four stamina-damage impact templates of Chain Lightning and Lightning Channel
// (since 0.2.0-dev.31.33, kiln#116, found by Fuzen777). Pure: the bytes of a template in, the patched copy out;
// gamedata_impactlife.cpp serves the copies through kiln.assets before the game reads its resources. Host test:
// tests/impactlife_test.cpp.
//
// The game's data bug: the four templates' only components are DoNotSave, Impact, ImpactConfiguration and
// ImpactHierarchy, and their program 1704a6f1-a0a9-4c84-b31c-a95365b4d742 destroys its entity (DSELF) only when its hit
// takes the target's stamina to 0. Any other hit HALTs: the entity gets ImpactHalted, impact_simulation never runs it
// again, and with no LifeTime nothing ever destroys it, so its instance holds impact memory for the rest of the session.
// With a LifeTime the game's own lifetime program destroys the entity, and the Impact component's destroy callback ends
// the instance as for every other impact (docs/re/impact.md section 10, "How an instance ends"). The hit itself is done
// in the program's first run (no wait in its code), long before 2 s.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "gamedata.h"

namespace kc::impactlife {

struct Target {
    const char* name;
    const char* guid;
};
// The templates whose Impact runs the program (the server's and the client's game data, 26430253 / 26430625).
inline constexpr Target kStamina[] = {
    {"Base_Player_ApplyStaminaDamage_IntScaling", "02fe2e7a-aa7f-4707-b75c-9284381f5917"},
    {"Player_Spell_ChainLightningT2_ApplyStaminaDamage", "9ffd6c8a-d937-4be9-8d57-81461e3a3236"},
    {"Player_Spell_ChainLightningT5_ApplyStaminaDamage", "fb5e883d-0afe-4f1a-8bb4-1861274651f3"},
    {"Player_Spell_LightningChannelT4_ApplyStaminaDamage", "508c84a4-923c-448b-8fcf-860af1b34336"},
};
inline constexpr char kProgram[] = "1704a6f1-a0a9-4c84-b31c-a95365b4d742";  // program id 0x565222b9
inline constexpr int64_t kLifeNs = 2'000'000'000;                            // keen::Time: nanoseconds
inline constexpr uint32_t kImpactHash = 0xd6086b0du, kLifeTimeHash = 0xf22c253cu;  // FNV-1a-32 of the type names

// "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" -> the game's bytes (Windows order: the first three groups little-endian).
inline bool parse_guid(const char* s, uint8_t out[16]) {
    if (!s || std::strlen(s) != 36) return false;
    uint8_t b[16];
    int k = 0;
    for (int i = 0; i < 36;) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[i++] != '-') return false;
            continue;
        }
        auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
        const int hi = hex(s[i]), lo = hex(s[i + 1]);
        if (hi < 0 || lo < 0) return false;
        b[k++] = static_cast<uint8_t>(hi << 4 | lo);
        i += 2;
    }
    const uint8_t order[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    for (int i = 0; i < 16; ++i) out[i] = b[order[i]];
    return true;
}
// A program's id: FNV-1a-32 of its GUID's bytes (docs/re/impact.md section 1).
inline uint32_t fnv(const uint8_t g[16]) {
    uint32_t h = 0x811c9dc5u;
    for (int i = 0; i < 16; ++i) h = (h ^ g[i]) * 0x01000193u;
    return h;
}

// The template's Impact and LifeTime components (TemplateResource.components: a BlobArray of BlobVariant {hash, rel,
// size}). false + *why: not a component list that can be read.
struct Found {
    bool impact = false, lifetime = false;
    size_t impact_data = 0, life_data = 0;
    uint32_t impact_size = 0, life_size = 0;
};
inline bool components_of(const gd::TType* tmpl, const uint8_t* b, size_t len, Found* f, std::string* why) {
    *f = Found{};
    const gd::TField* cf = tmpl ? tmpl->field("components") : nullptr;
    if (!cf) return *why = "not a template type (no components)", false;
    if (len < size_t{cf->offset} + 8) return *why = "the template's component list is not readable", false;
    int32_t rel = 0;
    uint32_t count = 0;
    std::memcpy(&rel, b + cf->offset, 4);
    std::memcpy(&count, b + cf->offset + 4, 4);
    const int64_t list = static_cast<int64_t>(cf->offset) + rel;
    if (count > 4096 || (count && (!rel || list < 0 || static_cast<uint64_t>(list) + count * 12ull > len)))
        return *why = "the template's component list is not readable", false;
    for (uint32_t i = 0; i < count; ++i) {
        const size_t e = static_cast<size_t>(list) + i * 12ull;
        uint32_t hash = 0, size = 0;
        int32_t r = 0;
        std::memcpy(&hash, b + e, 4);
        std::memcpy(&r, b + e + 4, 4);
        std::memcpy(&size, b + e + 8, 4);
        const int64_t data = static_cast<int64_t>(e) + 4 + r;
        if (data < 0 || static_cast<uint64_t>(data) + size > len) return *why = "a component's data lies outside the template's bytes", false;
        if (hash == kImpactHash) f->impact = true, f->impact_data = static_cast<size_t>(data), f->impact_size = size;
        if (hash == kLifeTimeHash) f->lifetime = true, f->life_data = static_cast<size_t>(data), f->life_size = size;
    }
    return true;
}

enum class Verdict { Patched, NotTemplate, NoImpact, OtherProgram, HasLifeTime, Failed };
inline const char* verdict_text(Verdict v) {
    switch (v) {
        case Verdict::Patched: return "patched";
        case Verdict::NotTemplate: return "not a template Kiln can read";
        case Verdict::NoImpact: return "it has no Impact component";
        case Verdict::OtherProgram: return "its Impact runs another program";
        case Verdict::HasLifeTime: return "it has a LifeTime already";
        case Verdict::Failed: return "the copy could not be made";
    }
    return "?";
}
// The patched copy of a template: checked first (a template whose Impact runs `program` and that has no LifeTime), then
// LifeTime added (gd::boot_add_components: zeroed data behind the copy, the list kept in name order) with its lifeTime
// set to life_ns. endOfLife stays 0: lifetime_init sets it when an entity of the template is created.
inline Verdict patch(const gd::TType* tmpl, const uint8_t* b, size_t len, const uint8_t program[16], int64_t life_ns, std::vector<uint8_t>* out,
                     std::string* why) {
    Found f;
    if (!tmpl || tmpl->name != "keen::ecs::TemplateResource") return *why = "not keen::ecs::TemplateResource", Verdict::NotTemplate;
    if (!components_of(tmpl, b, len, &f, why)) return Verdict::NotTemplate;
    if (!f.impact || f.impact_size < 16) return Verdict::NoImpact;
    if (std::memcmp(b + f.impact_data, program, 16) != 0) return Verdict::OtherProgram;
    if (f.lifetime) return Verdict::HasLifeTime;
    const gd::TType* lt = gd::type_named("keen::ecs::LifeTime");
    const gd::TField* lf = lt ? lt->resolved()->field("lifeTime") : nullptr;
    const gd::TType* ft = lf ? lf->type() : nullptr;
    if (!ft || ft->resolved()->size != 8 || lf->offset + 8 > lt->resolved()->size)
        return *why = "keen::ecs::LifeTime has no 8-byte lifeTime on this build", Verdict::Failed;
    out->assign(b, b + len);
    size_t added = 0;
    if (!gd::boot_add_components(tmpl, {"LifeTime"}, out, &added, why) || added != 1) return Verdict::Failed;
    Found g;
    if (!components_of(tmpl, out->data(), out->size(), &g, why) || !g.lifetime || g.life_size < lf->offset + 8)
        return *why = "the LifeTime added is not in the copy", Verdict::Failed;
    std::memcpy(out->data() + g.life_data + lf->offset, &life_ns, 8);
    return Verdict::Patched;
}

}  // namespace kc::impactlife
