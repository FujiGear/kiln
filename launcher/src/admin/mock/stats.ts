// The browser mock's server stats, combat tally and the players' new fields (Kiln.Admin Ops.Stats.cs, Ops.Tally.cs,
// Ops.Players.cs; 0.2.0-dev.31.33). The mock serves them to every host on purpose: the launcher's own host must not show
// any of it, so a test (tests/admin-kilnwarden-only.spec.ts) opens the same server as the launcher and as Kilnwarden.
import type { MockWorld } from "./world";
import { OpError } from "./world";

type Obj = Record<string, unknown>;
// eslint-disable-next-line @typescript-eslint/no-explicit-any
type Any = any;

export const STATS_OPS = ["server_stats", "combat_tally"];
/** The other lanes' ops the map reads (lane B3's places, lane B4's teams and bases): a little of each, so a test sees the map's additions. */
export const MAP_DECK_OPS = ["places_list", "places_set", "teams_list", "bases_list", "powers_get", "powers_set", "item_edit_fields", "item_edits_list", "item_edits_set", "item_edits_remove", "progression_rules_get", "progression_rules_set"];
export const STATS_TOPICS = ["tally"];

const n = (req: Obj, k: string): number => {
  const v = req[k];
  if (typeof v !== "number" || !Number.isFinite(v)) throw new OpError(`${k} must be a number`);
  return v;
};

/** Adds the ops, the "tally" topic and the players' fields to a MockWorld (called from its constructor). */
export function installStats(w: MockWorld) {
  const W = w as unknown as Record<string, unknown> & { ops: string[]; topics: string[]; playerList: () => Any[] };
  for (const op of [...STATS_OPS, ...MAP_DECK_OPS]) if (!W.ops.includes(op)) W.ops.push(op);
  W.topics ??= [];
  for (const t of STATS_TOPICS) if (!W.topics.includes(t)) W.topics.push(t);

  let since = Math.floor(Date.now() / 1000) - 3 * 3600;
  let rows: Any[] = [
    { steamId: "76561198000000101", name: "Brannoc", dealtCreatures: 18420, dealtPlayers: 0, taken: 6310, kills: 143, playerKills: 0, deaths: 3 },
    { steamId: "76561198000000102", name: "Ysolde", dealtCreatures: 9120, dealtPlayers: 450, taken: 3100, kills: 77, playerKills: 1, deaths: 1 },
    { steamId: "76561198000000103", name: "Corvin", dealtCreatures: 1200, dealtPlayers: 0, taken: 980, kills: 9, playerKills: 0, deaths: 0 },
  ].map((r) => ({ ...r, since }));
  const places: Any[] = [{ name: "Ember Gate", pos: { x: 4300, y: 61, z: 1900 }, note: "" }];
  const powers = new Map<number, Record<string, boolean>>();
  const edits: Any[] = [];
  const rules: Any = { levelCap: null, skillPointsPerLevel: null, skillCost: 1 };
  const startedAt = Date.now() - 26 * 3600 * 1000;
  Object.assign(W, {
    op_server_stats: () => ({
      startedAt: new Date(startedAt).toISOString(), uptimeSeconds: Math.round((Date.now() - startedAt) / 1000), kilnVersion: w.kiln, apiVersion: "0.2.30",
      gameBuild: "26430253", slots: 16, players: w.players.length, entities: 48211, saveBytes: 73_400_320, worldFile: "3ad85aea",
      lastSaved: new Date(Date.now() - 4 * 60 * 1000).toISOString(), autosaveSeconds: 300, saveState: "idle",
    }),
    op_combat_tally: (req: Obj) => {
      if (req.reset === true) {
        rows = [];
        since = Math.floor(Date.now() / 1000);
        w.say("combat tally reset");
      } else if (req.reset !== undefined && typeof req.reset !== "boolean") throw new OpError("reset must be true or false");
      return JSON.parse(JSON.stringify(rows)) as Any;
    },
    op_places_list: () => JSON.parse(JSON.stringify(places)) as Any,
    op_places_set: (req: Obj) => {
      const name = typeof req.name === "string" ? req.name.trim() : "";
      if (!name) throw new OpError("name required");
      const at = { name, pos: { x: n(req, "x"), y: n(req, "y"), z: n(req, "z") }, note: typeof req.note === "string" ? req.note : "" };
      const i = places.findIndex((p) => p.name === name);
      if (i >= 0) places[i] = at;
      else places.push(at);
      return JSON.parse(JSON.stringify(places)) as Any;
    },
    op_powers_get: (req: Obj) => {
      const p = w.players.find((x) => x.entity === n(req, "entity"));
      if (!p) throw new OpError("That player is no longer in the world.");
      return { entity: p.entity, name: p.name, god: false, stamina: false, mana: false, noFall: false, aura: false, ...powers.get(p.entity) };
    },
    op_powers_set: (req: Obj) => {
      const cur = { ...(powers.get(n(req, "entity")) ?? {}) };
      for (const k of ["god", "stamina", "mana", "noFall", "aura"]) if (typeof req[k] === "boolean") cur[k] = req[k] as boolean;
      powers.set(n(req, "entity"), cur);
      return (W as Any).op_powers_get(req);
    },
    op_item_edit_fields: () => [{ field: "stackSize", type: "int", applies: "restart", min: 1, max: 9999 }, { field: "damage", type: "float", applies: "now", min: 0, max: 5000 }],
    op_item_edits_list: () => JSON.parse(JSON.stringify(edits)) as Any,
    op_item_edits_set: (req: Obj) => {
      edits.push({ item: String(req.item), field: String(req.field), value: req.value, applies: req.field === "damage" ? "now" : "restart" });
      return { applies: edits[edits.length - 1].applies, live: null, edits: JSON.parse(JSON.stringify(edits)) };
    },
    op_item_edits_remove: (req: Obj) => {
      const i = edits.findIndex((e) => e.item === req.item && e.field === req.field);
      if (i >= 0) edits.splice(i, 1);
      return { applies: "restart", live: null, untilRestart: true, edits: JSON.parse(JSON.stringify(edits)) };
    },
    op_progression_rules_get: () => ({ ...rules, running: { levelCap: 40, skillPointsPerLevel: 1 }, skillCostNote: "" }),
    op_progression_rules_set: (req: Obj) => { for (const k of ["levelCap", "skillPointsPerLevel", "skillCost"]) if (k in req) rules[k] = req[k]; return (W as Any).op_progression_rules_get(req); },
    op_teams_list: () => [{ id: "t-ember", name: "Ember Guard", color: "#e5530a", friendlyFire: false, members: ["76561198000000102"], leaders: ["76561198000000102"], names: {}, online: null, createdBy: null }],
    // the fixture's first base (two altars, one base) belongs to that team and is protected
    op_bases_list: () => [{
      id: "6f1c2a90-0000-4000-8000-000000000001", present: true, key: "6f1c2a90-0000-4000-8000-000000000001", name: "Brannoc's hall",
      altars: [{ entity: 5101, id: "6f1c2a90-0000-4000-8000-000000000001" }, { entity: 5102, id: "6f1c2a90-0000-4000-8000-000000000002" }],
      team: "t-ember", players: [], founder: null, zone: null,
      protect: { on: true, build: true, kinds: ["door", "container"], transfer: true, altar: true, allowAdmins: true },
    }],
    tallyTopic: () => ({ at: Date.now(), since, rows: JSON.parse(JSON.stringify(rows)) }),
  });
  // the players op and the state push carry the new fields: a user group with its rights, the second player in a team with a power on
  const list = W.playerList.bind(w);
  W.playerList = () => list().map((p: Any, i: number) => ({
    ...p, userGroupId: i === 0 ? 2 : 1, rights: i === 0 ? ["kickBan", "accessInventories", "editBase", "editWorld", "extendBase"] : ["editBase"],
    ...(i === 1 ? { team: { id: "t-ember", name: "Ember Guard", color: "#e5530a", leader: true }, powers: { god: true, aura: true } } : {}),
  }));
}
