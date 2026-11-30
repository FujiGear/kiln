// SPDX-License-Identifier: MIT
// The Gate's personalPins kind (EMBER #15 step 4; schema/registry/personalPins.json; client_gate.h): the current player's
// own map pins, client-owned, on the client world, beside kiln.markers' localMarkers. It answers through kiln.pins' own
// table, never the game's list: count is the published snapshot's count (kiln.pins copies it under its lock, so the read is
// any-thread), remove queues the calling mod's request through that table's remove, exactly as Markers.Pins.RemoveAsync
// does. No create (a pin spec is more than one JSON line, as localMarkers' set stays Kiln.Markers') and no clear. NO_SAVE:
// the game saves the pins with the character; Kiln keeps no copy.
#pragma once
#include <cstdint>
#include <string_view>

#include "services/kiln_pins.h"

#include "../../core/src/gate_schema.g.h"
#include "../../core/src/services/client_gate.h"

namespace kmk::pins {

// A pin id as the Gate's remove takes it (Pin.Id's text): a nonzero 64-bit number, decimal or 0x/0X hexadecimal, digits
// only (no sign, space or overflow). false: not an id.
bool parse_id(std::string_view text, uint64_t* out);

// One personalPins kind answering through `api` (kiln.pins' table: kmk::kPinsTable in the DLL, a fake's in tests). The DLL
// keeps one for the process and attaches its kind with the Gate once (markers.cpp attach_gate).
struct GateKind {
    explicit GateKind(const KilnPinsApi* api);
    kiln::clientgate::Kind kind;
};

}  // namespace kmk::pins
