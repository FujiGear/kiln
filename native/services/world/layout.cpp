// SPDX-License-Identifier: MIT
// gate: binder frame (kiln.world: the Gate's frame back-end and frame kind; component reads, tracked writes, CAS, programs and wraps are its engine side: gate_frame.h)
// The iterator layout of one of the game's own programs, from its descriptor (layout.h has the algorithm, shared with
// Kiln's programs). The descriptor lives in the game's image; its names are read through SEH-guarded copies.
#include "layout.h"

#include <cstdio>
#include <utility>

namespace kw {
namespace {

bool read_names(const NameListE& src, std::vector<std::string>& out, std::string& why, const char* list) {
    out.clear();
    if (!src.n) return true;
    if (!src.p || src.n > 160) {
        why = std::string(list) + ": a list out of bounds";
        return false;
    }
    std::vector<NameRef> refs(src.n);
    if (!seh_copy(refs.data(), src.p, src.n * sizeof(NameRef))) {
        why = std::string(list) + ": unreadable";
        return false;
    }
    for (const NameRef& r : refs) {
        char buf[121];
        if (!r.s || !r.n || r.n > 120 || !seh_copy(buf, r.s, r.n)) {
            why = std::string(list) + ": an unreadable name";
            return false;
        }
        out.emplace_back(buf, r.n);
    }
    return true;
}

// Since 0.2.0-dev.32.3 (LL #52): the lists of the descriptor the layout does not model, with their names, in words
// ("other_write_unser (DynamicEnemyMarker, Velocity)"); empty when it uses none.
std::string unmodelled(const EngineDesc& d) {
    std::string text;
    const std::pair<const char*, const NameListE*> lists[] = {
        {"other_write_unser", &d.other_write_unser}, {"all_read", &d.all_read}, {"all_write", &d.all_write}};
    for (const auto& [label, list] : lists) {
        if (!list->n) continue;
        std::vector<std::string> names;
        std::string ignored;
        if (!text.empty()) text += " and ";
        text += label;
        if (!read_names(*list, names, ignored, label)) continue;
        text += " (";
        for (size_t i = 0; i < names.size(); ++i) text += (i ? ", " : "") + names[i];
        text += ')';
    }
    return text;
}

}  // namespace

bool read_desc(const EngineDesc* desc, ProgramLayout& out, bool* no_view, std::string& why) {
    EngineDesc d{};
    if (!desc || !seh_copy(&d, desc, sizeof d)) {
        why = "the descriptor is unreadable";
        return false;
    }
    if (no_view) *no_view = d.other_write_unser.n || d.all_read.n || d.all_write.n;
    if (no_view && *no_view) why = "it uses " + unmodelled(d) + ", which kiln.world's layout does not model";
    char name[121] = {};
    if (d.name.s && d.name.n && d.name.n <= 120) seh_copy(name, d.name.s, d.name.n);
    out = ProgramLayout{};
    out.name = name;
    const NameListE* src[L_COUNT] = {&d.tpl, &d.tpl_opt, &d.read, &d.read_opt, &d.write, &d.write_opt, &d.sys_read,
                                     &d.sys_write, &d.other_tpl, &d.other_read, &d.other_write, &d.with, &d.without,
                                     &d.any_of, &d.events_in, &d.events_out};
    for (int id = 0; id < L_COUNT; ++id)
        if (!read_names(*src[id], out.lists[id].names, why, kListName[id])) return false;
    out.sread_opt = d.sys_read_opt;
    out.swrite_opt = d.sys_write_opt;
    return true;
}

bool contract_text(const EngineDesc* desc, std::string& out, std::string& why) {
    EngineDesc d{};
    if (!desc || !seh_copy(&d, desc, sizeof d)) {
        why = "the descriptor is unreadable";
        return false;
    }
    const std::pair<const char*, const NameListE*> lists[] = {
        {"tpl", &d.tpl}, {"tpl_opt", &d.tpl_opt}, {"read", &d.read}, {"read_opt", &d.read_opt}, {"write", &d.write},
        {"write_opt", &d.write_opt}, {"add", &d.add}, {"remove", &d.rem}, {"sys_read", &d.sys_read},
        {"sys_write", &d.sys_write}, {"other_tpl", &d.other_tpl}, {"other_read", &d.other_read},
        {"other_write", &d.other_write}, {"other_write_unser", &d.other_write_unser}, {"with", &d.with},
        {"without", &d.without}, {"any_of", &d.any_of}, {"all_write", &d.all_write}, {"all_read", &d.all_read},
        {"events_in", &d.events_in}, {"events_out", &d.events_out}};
    static_assert(sizeof lists / sizeof lists[0] == 21, "chapter 06a 9.7: the descriptor's 21 lists");
    out.clear();
    std::vector<std::string> names;
    for (const auto& [label, list] : lists) {
        if (!read_names(*list, names, why, label)) return false;
        out += label;
        out += '=';
        for (size_t i = 0; i < names.size(); ++i) {
            if (i) out += ',';
            out += names[i];
        }
        out += '\n';
    }
    char tail[160];
    std::snprintf(tail, sizeof tail, "sys_read_opt=%016llx\nsys_write_opt=%016llx\nsys_write_parallel=%016llx\nflags=%08x\ninterval=%u\n",
                  static_cast<unsigned long long>(d.sys_read_opt), static_cast<unsigned long long>(d.sys_write_opt),
                  static_cast<unsigned long long>(d.sys_write_parallel), d.flags, d.interval);
    out += tail;
    return true;
}

bool game_layout(const EngineDesc* desc, uintptr_t world, ProgramLayout& out, std::string& why) {
    bool no_view = false;
    if (!read_desc(desc, out, &no_view, why)) return false;
    if (no_view) return false;  // why: read_desc's (the lists and their names)
    if (!resolve_indices(out, world, why)) return false;
    layout(out, [&](int list, size_t i) { return static_cast<uint32_t>(out.lists[list].index[i]); });
    return true;
}

}  // namespace kw
