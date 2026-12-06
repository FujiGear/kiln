// SPDX-License-Identifier: MIT
// EMF's MIT entity-hit rule policy, independent of game pointers and native
// worker access.
#pragma once
#include "emf/emf_api.h"
#include <shared_mutex>
#include <string>
#include <vector>
namespace kemf::hits {
bool rule_valid(const EmfHitRule &, std::string *why);
bool rule_matches(const EmfHitRule &, const EmfHit &, uint8_t attacker_class, uint8_t target_class);
class Rules {
    mutable std::shared_mutex mutex_;
    std::vector<std::pair<uint32_t, EmfHitRule>> rules_;
    uint32_t next_ = 1;

  public:
    uint32_t add(const EmfHitRule &, std::string *why);
    bool remove(uint32_t);
    size_t size() const;
    void apply(EmfHit &, uint8_t attacker_class, uint8_t target_class) const;
};
} // namespace kemf::hits
