// SPDX-License-Identifier: MIT
// kiln.content registry stage: the game's bytes through its reflection, for the model (model.cpp) and the boot back-end.
//
// The model reaches gamedata's walker (gd::resolve, gd::node_json) through these plain functions, implemented in
// model_bytes.cpp next to the walker, so model.cpp and its host test stay free of gamedata's headers and of the game's
// types. A node is an opaque type and an address inside bytes the
// caller holds (a copy of a resource: every offset in it is self-relative).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "nlohmann/json.hpp"

namespace kc::rbytes {

// Codex R3-03: what a read may still make of a registry view batch's answer (kiln.registry.view read_many_json, 64 MiB). left: the
// bytes of compact JSON text the value may take, each value charged as it is made (its text as json::dump writes it; a float its
// shortest digits, never more than dump's), a list's brackets and commas before its first element; over: the read stopped because
// the value would take more (it then returns false and *why says so; nothing more of the value is made). A read given none is
// unbounded.
struct Budget {
    size_t left = SIZE_MAX;
    bool over = false;
    bool take(size_t n) {  // false (and over, nothing left) when n is more than is left
        if (over || n > left) return over = true, left = 0, false;
        left -= n;
        return true;
    }
};

struct Node {
    const void* type = nullptr;  // gd::TType of the node
    uintptr_t addr = 0;
    uintptr_t begin = 0;  // owning resource span (0 size: a live-memory node, guarded reads only)
    size_t size = 0;
    bool tmpl = false;  // a keen::ecs::TemplateResource root: a path may start at a component by its type
};
// The root of a resource's bytes of the root type named type. false + *why: no such struct type on this build, or the bytes
// are shorter than it.
bool root(const void* data, size_t len, const std::string& type, Node* out, std::string* why);
// The elements of the array member at path below at.
bool elements(const Node& at, const std::string& path, std::vector<Node>* out, std::string* why);
// The member at path below at ("" the node itself) as node_json gives it (several, for a "[*]" path: a list). false + *why.
// budget (Codex R3-03, every read below too): what the value may take; over it, false and budget->over (nullptr: unbounded).
bool member(const Node& at, const std::string& path, nlohmann::json* out, std::string* why, Budget* budget = nullptr);
// member, with the kind of each variant (dev.32 J1d, the registry views): a variant's value is an object with "$type", its
// qualified type (Kiln's part), and its members (a struct of one scalar too). object: a struct the path names (a variant's kind
// it selects, a list's element) is such an object too, never the one scalar it may hold. Every other value is member's.
bool member_typed(const Node& at, const std::string& path, nlohmann::json* out, std::string* why, bool object = false, Budget* budget = nullptr);
// fix-views-perf: one member of every element of the list at path list below at (a column), as member_typed gives that member inside
// the list read whole: *out an array, one value per element (null where an element has no such member). rest: a dotted member
// path below each element ("" the element itself; "$type" each variant element's qualified type, null for an empty one).
bool column(const Node& at, const std::string& list, const std::string& rest, nlohmann::json* out, std::string* why, Budget* budget = nullptr);
// A member name that identifies things (ids, GUIDs): read-only (gd::identity_field).
bool identity(const std::string& name);

}  // namespace kc::rbytes
