// SPDX-License-Identifier: MIT
// kiln.content registry: the live back-end's conversions lifted out of their binders (client-only step 3). A client-local live
// field (side client, joinedClient localOnly) is proven offline (proof.cpp client_offline_sample, kilnctl regproof
// client_offline.rs) only through its conversion here: registry_live.cpp's binder and the offline proof call the same pure
// function on the same bytes. Every future client-local live conversion has to be lifted the same way (into this header, named in
// kOffline, its binder calling it) to be provable offline; kilnctl leaves a client-local live row whose conv is not here unproven.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "ir.h"

namespace kc::registry::liveconv {

// The widest slot the live back-end writes (content.h kSlotBytes; registry_live.cpp checks they agree).
inline constexpr size_t kMaxBytes = 16;

// The live conversions with an offline-provable function here (kilnctl client_offline.rs OFFLINE_LIVE_CONVS lists the same).
inline constexpr const char* kOffline[] = {"unlock"};
inline bool offline(const std::string& conv) {
    for (const char* c : kOffline)
        if (conv == c) return true;
    return false;
}

inline bool zero(const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n; ++i)
        if (p[i]) return false;
    return true;
}

// ---- unlock (recipes.unlock): "always" clears the recipe's knowledge requirement, "game" keeps the game's ----
// The member the binder writes (bind_unlock: the recipe's top-level member, whatever the row's paths say).
inline constexpr const char* kUnlockMember = "knowledgeRequirement";
// The Kiln value the requirement's n bytes read as: none at all (every byte zero) "always", else "game".
inline Value unlock_value(const uint8_t* bytes, size_t n) { return Value::text(zero(bytes, n) ? "always" : "game"); }
// The n bytes value v puts over below: "always" zeros; "game" below, or orig (the game's original bytes) where below is cleared.
// false + *why: v is neither.
inline bool unlock_bytes(const Value& v, const uint8_t* below, const uint8_t* orig, size_t n, uint8_t* out, std::string* why) {
    if (v.kind != Value::Text || (v.t != "always" && v.t != "game")) return *why = "unlock is game or always", false;
    if (v.t == "always") std::memset(out, 0, n);
    else std::memcpy(out, zero(below, n) ? orig : below, n);
    return true;
}

}  // namespace kc::registry::liveconv
