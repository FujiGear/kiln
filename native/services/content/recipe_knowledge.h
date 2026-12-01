// SPDX-License-Identifier: MIT
// The recipes a mod registered, for the game's knowledge table (since 0.2.0-dev.32.3). The game marks a recipe "new" in
// its crafting menus until the player's knowledge has flag 0 on the recipe's id (the row's hover sends it). The server
// keeps that flag only for ids its knowledge table lists, and the table is built at start, before any recipe registers
// (docs/re/quests.md "The crafting menu's new mark"). So kiln.content writes down every recipe a mod registered, and
// kiln.knowledge's boot build gives each of them the player object the game's own recipes have, from the next start
// (native/services/quests/questpack.cpp auto_recipe_knowledge).
//   kiln/data/kiln-quests/native/<mod>.recipes.json: {"format": 1, "comment": "...", "recipes": ["0x<id>", ...]}
// The record only grows: a recipe a mod no longer has keeps an unused object until the file is deleted (harmless: the
// game's save keeps only flags a player has, and a load drops ids the table does not list).
// The writer is newcontent.cpp (kiln-content.dll), the reader native_pack.cpp (kiln-quests.dll). Both include this header,
// so they agree on the format. Portable: the host tests use it as is.
#pragma once
#include <cstdint>
#include <cstdio>
#include <set>
#include <string>

#include "nlohmann/json.hpp"

namespace kiln::recipe_knowledge {

constexpr int kFormat = 1;
// At most this many ids are read from one mod's file (a damaged or hostile file stays bounded).
constexpr size_t kMaxPerMod = 65536;
constexpr const char* kComment =
    "the recipes this mod registered, written by Kiln (kiln.content) so that the game's crafting menus clear their \"new\" mark on them "
    "from the next start: docs/kiln/services/content.md \"New marks\". Safe to delete: Kiln writes it again.";

// The file's name beside the quests' code export (kiln/data/kiln-quests/native/).
inline std::string file_name(const std::string& mod) { return mod + ".recipes.json"; }

inline std::string serialize(const std::set<uint32_t>& ids) {
    nlohmann::ordered_json list = nlohmann::ordered_json::array();
    for (uint32_t id : ids) {
        char b[16];
        std::snprintf(b, sizeof b, "0x%08x", id);
        list.push_back(b);
    }
    nlohmann::ordered_json doc = {{"format", kFormat}, {"comment", kComment}, {"recipes", list}};
    return doc.dump(2) + "\n";
}

// The ids of a file's text: an id that is not "0x" and 1..8 hex digits, or is 0, is skipped. A text that is not this
// format gives none. Returns false for no usable document (unreadable JSON, another format).
inline bool parse(const std::string& text, std::set<uint32_t>* out) {
    const auto doc = nlohmann::json::parse(text, nullptr, false, true);
    if (doc.is_discarded() || !doc.is_object()) return false;
    const auto format = doc.find("format");
    if (format == doc.end() || !format->is_number_integer() || format->get<int64_t>() != kFormat) return false;
    const auto list = doc.find("recipes");
    if (list == doc.end() || !list->is_array()) return false;
    for (const auto& v : *list) {
        if (out->size() >= kMaxPerMod) break;
        if (!v.is_string()) continue;
        const std::string& s = v.get_ref<const std::string&>();
        if (s.size() < 3 || s.size() > 10 || s[0] != '0' || (s[1] != 'x' && s[1] != 'X') ||
            s.find_first_not_of("0123456789abcdefABCDEF", 2) != std::string::npos)
            continue;
        const uint32_t id = static_cast<uint32_t>(std::stoul(s.substr(2), nullptr, 16));
        if (id) out->insert(id);
    }
    return true;
}

}  // namespace kiln::recipe_knowledge
