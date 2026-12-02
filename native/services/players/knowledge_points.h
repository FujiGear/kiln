// SPDX-License-Identifier: MIT
// Pure reward arithmetic. Amounts stay bytes in the resource; their sum is a 32-bit number, never an 8-bit accumulator.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>
namespace kiln::progression {
template<class Amounts, class Owned>
uint32_t knowledge_sum(const Amounts& amounts, Owned owned) {
    uint32_t sum = 0;
    for (size_t i = 0; i < amounts.size(); ++i)
        if (owned(i)) sum += amounts[i];
    return sum;
}
struct KnowledgeGrant { uint32_t points = 0; std::vector<size_t> entries; };
// The largest representable amount no greater than requested. Each unowned flag may be used once. Record immutable
// predecessor nodes: an in-place DP's predecessor cells may later be overwritten by another choice of the same flag.
inline KnowledgeGrant knowledge_grant(const std::vector<uint8_t>& amounts, uint32_t requested) {
    uint32_t total = 0;
    for (uint8_t a : amounts) total += a;
    const uint32_t limit = std::min(total, requested);
    struct Node { size_t entry; int previous; };
    std::vector<Node> nodes;
    std::vector<int> paths(size_t{limit} + 1, -1);
    paths[0] = -2;
    for (size_t i = 0; i < amounts.size(); ++i) {
        const uint32_t a = amounts[i];
        if (!a || a > limit) continue;
        for (uint32_t n = limit; n >= a; --n) {
            if (paths[n] != -1 || paths[n - a] == -1) continue;
            nodes.push_back({i, paths[n - a]});
            paths[n] = static_cast<int>(nodes.size() - 1);
        }
    }
    KnowledgeGrant result;
    result.points = limit;
    while (result.points && paths[result.points] == -1) --result.points;
    for (int at = paths[result.points]; at >= 0; at = nodes[at].previous) result.entries.push_back(nodes[at].entry);
    std::reverse(result.entries.begin(), result.entries.end());
    return result;
}
}  // namespace kiln::progression
