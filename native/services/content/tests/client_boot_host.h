// SPDX-License-Identifier: MIT
// The offline client boot proof's host harness (client-only step 3; kilnctl regproof client_boot.rs, regmap/README.md "Client
// records"): Linux, no Wine, no game process. It runs Kiln's REAL boot writer (registry/boot_bridge.cpp, through
// registry/proof.cpp client_boot) over COPIED unpatched client resources, decoded with the client exe's reflected layouts (a
// tools/kfc/kfc.py types --closure dump), and writes the proof kilnctl judges. Never shipped (tests/ is not packaged); built by
// client_boot_harness.sh with the host stand-in of the game's side (registry_model_fakes.cpp).
#pragma once
#include <string>

#include "../registry/ir.h"

namespace kc::registry::clientboot {

// The reflection dump's types as the game's for gamedata's walker on the host (registry_model_fakes.cpp named() / hashed()):
// each struct's base chain's fields first, enums' values, a bitmask's flag enum, typedefs kept (TType::resolved follows them).
// false + *why: not a dump (no "types" list), a type without a name.
bool load_types(const json& dump, std::string* why);

// One request (kilnctl regproof, client_boot.rs; format 1, "kind": "registry-client-boot-request") over its copied resources:
//   "side": "client", "exeSha256", "regmapDigest", "archive": {...} (the identities the proof records)
//   "refl": the client exe's reflection dump (its exe_sha256 must be exeSha256)
//   "regmap": a regmap/common folder (its digest must be regmapDigest)
//   "resources": [{"guid", "type", "part", "file", "sha256"}] the copied resources (each file's bytes must have its sha256)
// The proof document ("kind": "registry-client-boot", proof.h client_boot), or null + *why when an identity does not hold or
// an input cannot be read (nothing is proven then). schema: the generated one (the harness), a test's fixture.
json run_request(const json& request, const Schema& schema, std::string* why);

}  // namespace kc::registry::clientboot
