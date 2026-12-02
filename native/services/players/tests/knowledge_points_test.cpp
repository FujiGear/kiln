// SPDX-License-Identifier: MIT
#include <cassert>
#include <cstdio>
#include <vector>
#include "../knowledge_points.h"
int main() {
    using namespace kiln::progression;
    std::vector<uint8_t> amounts(78, 10);
    assert(knowledge_sum(amounts, [](size_t) { return true; }) == 780);
    assert(knowledge_sum(amounts, [](size_t i) { return i < 27; }) == 270);
    assert(knowledge_sum(amounts, [](size_t) { return false; }) == 0);
    const std::vector<uint8_t> rewards{2, 2, 5};
    auto p = knowledge_grant(rewards, 5);
    assert(p.points == 5 && p.entries == std::vector<size_t>{2});
    p = knowledge_grant(rewards, 3);
    assert(p.points == 2 && p.entries.size() == 1);
    p = knowledge_grant(rewards, 1);
    assert(p.points == 0 && p.entries.empty());
    p = knowledge_grant(rewards, 0xffffffffu);
    assert(p.points == 9 && p.entries.size() == 3);
    p = knowledge_grant({0, 0, 0}, 10);
    assert(p.points == 0 && p.entries.empty());
    std::puts("knowledge_points_test: 8 PASS, 0 FAIL");
}
