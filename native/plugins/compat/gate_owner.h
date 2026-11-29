// SPDX-License-Identifier: MIT
// The Gate's side of a hosted loader (dev.32 round 3, lane G5b; owner decision D13, DESIGN 5.2): every plugin that hosts
// another loader's packages (kiln-emf, kiln-set, kiln-shroudtopia, kiln-greeneye, kiln-shroudforge, kiln-enshwick,
// kiln-flame, kiln-dllmod, kiln-ember) names each package to kiln.gate as a sub-owner of its own owner, and files the writes
// it makes for that package under it. Header-only and portable (no Windows): host tests include it with a fake KilnApi.
//  - sub_owner: kiln.gate bind_foreign(host, loader, package): an owner that reports as "<loader>:<package>" (lower case),
//    always generation 0 (packages were built for other loaders: relative ops keep the game-value base), revoked with the
//    host. On a core without kiln.gate (or when it refuses) a plain core owner of the same name, so log lines, content
//    layers and the old services' owner checks see the same "<loader>:<package>" either way;
//  - package_name: what bind_foreign takes of a package's name (no ':' '"' or control characters, at most 128 bytes);
//  - note_write: a write the host already made itself for that owner (kiln.hooks note_owned: the bytes stay as they are,
//    the Gate journals them as the owner's raw entry, reverted with compare-before-write when the owner goes, unless KEEP).
//    False when nothing recorded it (an older core, no Gate, a full queue): the write itself is never affected.
// gate: binder hosted (the hosted loaders' sub-owners and their raw notes, through kiln.gate and kiln.hooks)
#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>

#include "kiln_api.h"
#include "services/kiln_gate.h"
#include "services/kiln_hooks.h"

namespace kcompat::gate {

// A package's name as bind_foreign takes it: control characters, ':' and '"' become '_', cut to 128 bytes, "?" when empty.
inline std::string package_name(std::string_view package) {
    std::string p(package.substr(0, 128));
    for (char& c : p)
        if (static_cast<unsigned char>(c) < 0x20 || c == ':' || c == '"') c = '_';
    return p.empty() ? std::string("?") : p;
}

inline const KilnGateApi* gate_table(const KilnApi* api) {
    if (!api || !api->service) return nullptr;
    const auto* g = static_cast<const KilnGateApi*>(api->service(KilnStr{KILN_GATE_SERVICE, sizeof(KILN_GATE_SERVICE) - 1}, KILN_GATE_VERSION));
    if (!g || g->header.size < offsetof(KilnGateApi, bind_foreign) + sizeof(void*) || !g->bind_foreign) return nullptr;
    return g;
}

// A plain core owner "<loader>:<package>" (lower case), not bound to kiln.gate: what sub_owner falls back to, and what a host
// gives a package it does not run at this start (kiln-emf: a package switched off, package_owner.h), so that kiln.gate's
// hosted_state does not count it as there.
inline KilnOwner plain_owner(const KilnApi* api, std::string_view loader, std::string_view package) {
    if (!api || !api->owner_create) return 0;
    const std::string p = package_name(package);
    std::string id(loader);
    id += ':';
    for (char c : p) id += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;  // the Gate's own folding
    return api->owner_create(KilnStr{id.data(), id.size()});
}

// The package's sub-owner (see the top). `bound` (may be NULL): true when kiln.gate bound it to the host.
inline KilnOwner sub_owner(const KilnApi* api, KilnOwner host, std::string_view loader, std::string_view package, bool* bound = nullptr) {
    if (bound) *bound = false;
    if (!api) return 0;
    const std::string p = package_name(package);
    if (const KilnGateApi* g = gate_table(api); g && host) {
        KilnOwner out = 0;
        if (g->bind_foreign(host, KilnStr{loader.data(), loader.size()}, KilnStr{p.data(), p.size()}, &out) == KILN_OK && out) {
            if (bound) *bound = true;
            return out;
        }
    }
    return plain_owner(api, loader, package);
}

// kiln.hooks with note_owned (0.2.0-dev.32 round 3), else NULL
inline const KilnHooksApi* hooks_with_note(const KilnApi* api) {
    if (!api || !api->service) return nullptr;
    const auto* h = static_cast<const KilnHooksApi*>(api->service(KilnStr{KILN_HOOKS_SERVICE, sizeof(KILN_HOOKS_SERVICE) - 1}, 1));
    if (!h || h->header.size < offsetof(KilnHooksApi, note_owned) + sizeof(void*) || !h->note_owned) return nullptr;
    return h;
}

inline bool note_write(const KilnHooksApi* hooks, KilnOwner owner, uintptr_t address, const void* before, const void* after, size_t n,
                       uint32_t removal, std::string_view source) {
    if (!hooks || !owner || !n) return false;
    for (size_t at = 0; at < n; at += 4096) {  // note_owned takes 4096 bytes at most: longer writes as several rows
        const size_t take = n - at < 4096 ? n - at : 4096;
        if (hooks->note_owned(owner, address + at, static_cast<const uint8_t*>(before) + at, static_cast<const uint8_t*>(after) + at, take,
                              removal, KilnStr{source.data(), source.size()}) != KILN_OK)
            return false;
    }
    return true;
}

}  // namespace kcompat::gate
