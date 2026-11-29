// Synthetic Kiln identifiers only; no extracted game data.
export function registryFixture() {
  return {
    format: 1, pid: 4242, written: new Date().toISOString(), generation: 2, phase: "worldLoad",
    schema: { registrySchema: 1, registries: { items: "0.1.0" } },
    regmap: { side: "client", exeSha256: "f".repeat(64), record: null, verified: true },
    base: { origin: "live", writer: "none" }, order: [], orderSource: "kiln.host", plan: null,
    fields: [{ registry: "items", id: "game:fixture_stack", field: "maxStack", applies: "worldLoad",
      base: { origin: "archive", value: 10 }, writers: [
        { kind: "oldPack", mod: "earlier", op: 20, value: 20, certainty: "certain" },
        { kind: "registry", mod: "stacker", stage: "alter", n: 0, op: { mul: 2 }, value: 40, certainty: "certain" },
      ], result: 40, winner: "stacker" }],
    conflicts: [
      { registry: "items", id: "game:fixture_stack", field: "items[game:fixture_stack].maxStack", kind: "composedOn", winner: "stacker", loser: "earlier", certainty: "certain", text: "stacker composes on earlier" },
      { registry: "items", id: "game:fixture_stack", field: "items[game:fixture_stack].maxStack", kind: "skipped", winner: null, loser: "stacker", certainty: "bestEffort", text: "Another writer changed the field; preserved for this world" },
    ],
    refused: [
      { mod: "late", source: "", stage: "alter", n: 0, registry: "balance", field: "levelCap", reason: "RestartRequired: balance.levelCap is read at game start" },
      { mod: "unknown", source: "", stage: "alter", n: 1, registry: "items", field: "maxStack", reason: "Unproven: items.maxStack (no verified mapping for this build)" },
    ],
    added: [], removed: [], counts: { fields: 1, conflicts: 2, refused: 2, added: 0, removed: 0 },
    truncated: { fields: 0, conflicts: 0, refused: 0, added: 0, removed: 0, writers: 0 },
  };
}
export function emptyRegistryFixture() {
  const r = registryFixture();
  return { ...r, fields: [], conflicts: [], refused: [], counts: { fields: 0, conflicts: 0, refused: 0, added: 0, removed: 0 } };
}
/** A report in the shape native/services/content/registry/report.cpp writes for a large rebalance mod set: `count` field
 * rows (all retained up to the native cap of 20,000), each with `writers` registry writers. Synthetic names only. */
export function nativeShapedReport(count: number, writers = 1, total = count) {
  const r = registryFixture();
  const fields = Array.from({ length: count }, (_, n) => {
    const id = `game:fixture_item_${String(n).padStart(5, "0")}`;
    return {
      registry: "items", id, field: n % 2 ? "maxStack" : "weight", applies: "worldLoad",
      base: { origin: "archive", value: 10 + (n % 50) },
      writers: Array.from({ length: writers }, (_, w) => ({
        kind: "registry", mod: `rebalance_${w}`, stage: "alter", source: "content/rebalance.json", n: n * writers + w,
        op: { mul: 1.5 }, value: 15 + (n % 50) + w, certainty: "certain",
      })),
      result: 15 + (n % 50) + writers - 1, winner: `rebalance_${writers - 1}`,
    };
  });
  return {
    ...r, kiln: "0.2.0-dev.31",
    regmap: { side: "client", exeSha256: "f".repeat(64), record: `regmap/client/${"f".repeat(64)}.json`, verified: true },
    order: Array.from({ length: writers }, (_, w) => ({ mod: `rebalance_${w}`, version: "1.0.0", editsHash: "9c1f" })),
    fields, conflicts: [], refused: [],
    counts: { fields: total, conflicts: 0, refused: 0, added: 0, removed: 0 },
    truncated: { fields: total - count, conflicts: 0, refused: 0, added: 0, removed: 0, writers: 0 },
  };
}
/** registry.json with the Gate's members (since 0.2.0-dev.32 round 3, native report.cpp gate_members) and a definitions field
 * where old-SDK layers lie below new-SDK ones. Synthetic Kiln identifiers only. */
export function gateRegistryFixture() {
  const r = registryFixture();
  return {
    ...r,
    fields: [...r.fields, { registry: "items", id: "game:fixture_logs", field: "maxStack", applies: "worldLoad", base: { origin: "archive", value: 250 },
      writers: [
        { kind: "code", mod: "bigstacks", op: 1000, value: 1000, certainty: "certain" },
        { kind: "registry", mod: "newstacks", stage: "alter", n: 0, generation: 1, base: "game", gameValue: 250, stacked: 2000, op: { mul: 2, base: "game" }, value: 500, certainty: "certain" },
      ], result: 500, winner: "newstacks" }],
    gate: { format: 1, written: new Date().toISOString(), holdsEnabled: true,
      worlds: { server: { step: 90, turns: 90, queued: 0, holds: 2, turnUsLast: 12, turnUsMax: 40, holdLag: 0 }, client: { step: 0, turns: 0, queued: 0, holds: 0 } },
      owners: [], sameTurn: [], refusals: [],
      removals: [
        { mod: "gone", ref: "creatureState[e:3.1].health", outcome: "reverted", step: 80 },
        { mod: "gone", ref: "creatureState[e:3.1].attributes.stamina", outcome: "drifted", detail: "released", who: "the game", step: 80 },
        { mod: "failed", ref: "creatureState.health", outcome: "parked" },
      ],
      counts: { holds: 2, holdMods: 1, once: 1, raw: 1, sameTurn: 0, bestEffort: 2, reverted: 1, drifted: 1, parked: 1 }, truncated: {} },
    instance: [
      { registry: "creatureState", field: "attributes.stamina", keys: 2, gameChanges: 14, holdLag: 0, sample: ["e:1.1", "e:2.1"],
        writers: [{ who: "staminapin", kind: "hold:min", generation: 1, keys: 2, removal: "keep", cadence: "step" }] },
      { registry: "creatureState", field: "health", keys: 1, gameChanges: 0, holdLag: 0, sample: ["e:1.1"],
        writers: [{ who: "oldheal", kind: "once", generation: 0, keys: 1, removal: "revert" }] },
    ],
    raw: [{ ref: "sym:game.server.secretTickRate", at: "addr:0xDEADBEEF00", kind: "write", who: "nativetick", generation: 0, class: "data", covered: "items.maxStack", writes: 3 }],
    events: [{ ref: "impactEvents[event].damage", event: "impactEvents", field: "damage", writers: [{ who: "e1", writes: 2, overridden: 1, overriddenBy: "e2" }, { who: "e2", writes: 1, overridden: 0 }] }],
    actions: [{ action: "creatureState.damage", writers: [{ who: "oldcombat", calls: 5, noted: 5, refused: 0, pending: 0, slow: 0 }] }],
    loaders: [{ loader: "emf", how: "hosted", ownCode: "bestEffort", packages: ["emf:big_stacks"] }, { loader: "shroudlink", how: "outside", bestEffort: true, detail: "installed beside Kiln" }],
    declared: [{ registry: "mymod:quests", declaredBy: "mymod", source: "registries/quests.json", backend: "kiln", version: "1.0.0", fields: 3, entries: 2, provided: false }],
    assets: { format: 1, registry: "assets", counts: { entries: 1, layers: 2, served: 1, pending: 0, conflicts: 1 },
      entries: [{ id: "game:fixture_texture", kind: "texture", game: true, source: "game", winner: "retexture",
        layers: [{ who: "oldtex", generation: 0, served: false }, { who: "retexture", generation: 1, served: true }] }],
      conflicts: [{ asset: "game:fixture_texture", kind: "overridden", winner: "retexture", losers: ["oldtex"], certainty: "certain", text: "retexture's texture is served over oldtex's" }] },
  };
}
