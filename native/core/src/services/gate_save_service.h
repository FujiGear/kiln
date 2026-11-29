// SPDX-License-Identifier: MIT
// The in-core service kiln.internal.gate.records (gate_save_abi.h) around the engine of gate_save.h. The Gate core (G1a)
// attaches itself with set_core() at its init; until then a null core answers (no registry, nothing to save: every saved
// record is parked and written back unchanged, so nothing is lost on a build without the core).
#pragma once
#include "gate_save.h"
#include "gate_save_abi.h"

namespace kiln::gate_save {
// Called by the Gate core (or a test) before the first load; null puts the null core back. Not thread-safe against the
// table's calls: call it at init.
void set_core(Core* core);
// The C table (for kiln-saves.dll's gate_table member, and tests).
const KilnGateRecordsApi* table();
}  // namespace kiln::gate_save
