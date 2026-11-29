// SPDX-License-Identifier: MIT
// kiln.skills (dev.32 G6b): links between nodes the tree has (tree.h LinkDef, the skills registry's links of game nodes) built
// into the expanded SkillTreeResource, on a made-up resource of three game nodes (root R -> A -> B):
//  - R -> B: one more link record, in R's outgoingLinks and B's incomingLinks after their game links; verify() finds it whole
//  - A -> R (the two are linked already, the other way): nothing added, in the tree
//  - an unknown node and a node linked with itself: refused with their reason, nothing added
//  - no link definitions: the game's bytes as they are
// tree_links_test.sh builds and runs it.
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "tree.h"

using namespace kiln::skills;

namespace {
int failures = 0;
void check(bool ok, const std::string& what) {
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) ++failures;
}
uint32_t r32(const std::vector<uint8_t>& b, size_t at) {
    uint32_t v = 0;
    std::memcpy(&v, b.data() + at, 4);
    return v;
}
void w32(std::vector<uint8_t>& b, size_t at, uint32_t v) { std::memcpy(b.data() + at, &v, 4); }
void blob(std::vector<uint8_t>& b, size_t field, size_t at, uint32_t n) {
    w32(b, field, static_cast<uint32_t>(static_cast<int32_t>(static_cast<int64_t>(at) - static_cast<int64_t>(field)))), w32(b, field + 4, n);
}
constexpr uint32_t R = 0x10, A = 0x20, B = 0x30, L1 = 0x100, L2 = 0x200;

// header 16 | nodes 3 x 140 | links 2 x 16 | lists: R.out, A.in, A.out, B.in
std::vector<uint8_t> resource() {
    const size_t nodes = 16, links = nodes + 3 * kNode, lists = links + 2 * kLink;
    std::vector<uint8_t> b(lists + 4 * 4, 0);
    blob(b, 0, nodes, 3), blob(b, 8, links, 2);
    const uint32_t ids[3] = {R, A, B};
    for (int i = 0; i < 3; ++i) {
        const size_t n = nodes + i * kNode;
        w32(b, n + F::id, ids[i]);
        b[n + F::type] = i == 0 ? kRoot : kPassive;
    }
    w32(b, links + 0, L1), w32(b, links + 4, R), w32(b, links + 8, A);
    w32(b, links + kLink + 0, L2), w32(b, links + kLink + 4, A), w32(b, links + kLink + 8, B);
    w32(b, lists + 0, L1), blob(b, nodes + F::out, lists + 0, 1);                       // R.out
    w32(b, lists + 4, L1), blob(b, nodes + kNode + F::in, lists + 4, 1);                // A.in
    w32(b, lists + 8, L2), blob(b, nodes + kNode + F::out, lists + 8, 1);               // A.out
    w32(b, lists + 12, L2), blob(b, nodes + 2 * kNode + F::in, lists + 12, 1);          // B.in
    return b;
}
// a node's list of link ids in a built resource
std::vector<uint32_t> list_of(const std::vector<uint8_t>& b, uint32_t id, size_t field) {
    const size_t nodes = 0 + static_cast<int32_t>(r32(b, 0));
    const uint32_t nc = r32(b, 4);
    for (uint32_t i = 0; i < nc; ++i) {
        const size_t n = nodes + i * kNode;
        if (r32(b, n + F::id) != id) continue;
        std::vector<uint32_t> out;
        const int32_t rel = static_cast<int32_t>(r32(b, n + field));
        for (uint32_t k = 0; k < r32(b, n + field + 4); ++k) out.push_back(r32(b, n + field + rel + k * 4));
        return out;
    }
    return {};
}
}  // namespace

int main() {
    const std::vector<uint8_t> v = resource();
    std::vector<Def*> none;
    LinkDef add, already, unknown, self;
    add.from = "0x00000010", add.to = "0x00000030", add.owner_id = "linker";
    already.from = "0x00000020", already.to = "0x00000010", already.owner_id = "linker";
    unknown.from = "0x00000010", unknown.to = "0x00000099", unknown.owner_id = "linker";
    self.from = "0x00000020", self.to = "0x00000020", self.owner_id = "linker";
    std::vector<LinkDef*> links = {&add, &already, &unknown, &self};
    const Built b = build(v.data(), v.size(), none, false, true, false, &links);
    check(b.ok && b.added_links == 1 && b.links == 3 && b.added_nodes == 0, "one link added between game nodes, no node (" + std::to_string(b.added_links) + ")");
    const size_t lo = 8 + static_cast<int32_t>(r32(b.bytes, 8));
    check(r32(b.bytes, 12) == 3 && r32(b.bytes, lo + 2 * kLink + 4) == R && r32(b.bytes, lo + 2 * kLink + 8) == B, "its record: R -> B, after the game's two");
    const uint32_t id = r32(b.bytes, lo + 2 * kLink);
    check(list_of(b.bytes, R, F::out) == std::vector<uint32_t>{L1, id} && list_of(b.bytes, B, F::in) == std::vector<uint32_t>{L2, id},
          "in R's outgoing and B's incoming lists, after their game links");
    check(list_of(b.bytes, A, F::in) == std::vector<uint32_t>{L1} && list_of(b.bytes, A, F::out) == std::vector<uint32_t>{L2}, "A's lists as the game has them");
    check(add.state == kInTree && already.state == kInTree, "both are in the tree (A -> R: linked already, the other way)");
    check(unknown.state == kError && unknown.error.find("unknown node") != std::string::npos && self.state == kError &&
              self.error.find("itself") != std::string::npos, "an unknown node and a self link are refused: " + unknown.error + " / " + self.error);
    const json rep = verify(v.data(), v.size(), b.bytes.data(), b.bytes.size());
    check(rep.value("ok", false), "the round-trip check finds every game node and link: " + rep.dump());
    std::vector<LinkDef*> empty;
    const Built same = build(v.data(), v.size(), none, false, true, false, &empty);
    check(same.bytes == v && same.added_links == 0, "no link definitions: the game's bytes");
    std::printf("tree links: %d failed\n", failures);
    return failures ? 1 : 0;
}
