// SPDX-License-Identifier: MIT
// GameKnowledgeResource.skillPoints entries are root rewards; named well_NN knowledge flags are Elixir Well rewards.
// Read the names/id links from the game's query resource, never infer kind from the mutable reward amount. The three
// unnamed legacy entries remain root rewards. A plant_N / well_15.N alias is a root, not a whole-well reward.
#pragma once
#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>
namespace kc::registry::knowledge_rewards {
using Names = std::map<uint32_t, std::set<std::string>>;
inline std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
inline bool numbered(std::string_view name, std::string_view prefix) {
    return name.starts_with(prefix) && name.size() > prefix.size() &&
        std::all_of(name.begin() + static_cast<ptrdiff_t>(prefix.size()), name.end(), [](char c) { return c >= '0' && c <= '9'; });
}
inline void add_name(Names& names, uint32_t id, std::string name) { names[id].insert(lower(std::move(name))); }
inline std::string kind(const Names& names, uint32_t id) {
    const auto it = names.find(id);
    if (it != names.end()) {
        for (const auto& name : it->second)
            if (numbered(name, "additional_skillpoint_") || numbered(name, "plant_")) return "shroudRoot";
        for (const auto& name : it->second)
            if (numbered(name, "well_") || name == "wellcompleted") return "elixirWell";
    }
    return "shroudRoot";
}
inline std::string family(std::string_view field) {
    if (field == "skillPoints.shroudRoot") return "shroudRoot";
    if (field == "skillPoints.elixirWell") return "elixirWell";
    return {};
}
}  // namespace kc::registry::knowledge_rewards
