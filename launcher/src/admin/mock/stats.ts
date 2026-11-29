// The browser mock's server stats, combat tally and the players' new fields (Kiln.Admin Ops.Stats.cs, Ops.Tally.cs,
// Ops.Players.cs; 0.2.0-dev.31.33). The mock serves them to every host on purpose: the launcher's own host must not show
// any of it, so a test (tests/admin-kilnwarden-only.spec.ts) opens the same server as the launcher and as Kilnwarden.
import type { MockWorld } from "./world";
import { OpError } from "./world";

type Obj = Record<string, unknown>;
// eslint-disable-next-line @typescript-eslint/no-explicit-any
type Any = any;

export const STATS_OPS = ["server_stats", "combat_tally"];
export const STATS_TOPICS = ["tally"];

/** Adds the ops, the "tally" topic and the players' fields to a MockWorld (called from its constructor). */
export function installStats(w: MockWorld) {
  const W = w as unknown as Record<string, unknown> & { ops: string[]; topics: string[]; playerList: () => Any[] };
  for (const op of STATS_OPS) if (!W.ops.includes(op)) W.ops.push(op);
  W.topics ??= [];
  for (const t of STATS_TOPICS) if (!W.topics.includes(t)) W.topics.push(t);

  let since = Math.floor(Date.now() / 1000) - 3 * 3600;
  let rows: Any[] = [
    { steamId: "76561198000000101", name: "Brannoc", dealtCreatures: 18420, dealtPlayers: 0, taken: 6310, kills: 143, playerKills: 0, deaths: 3 },
    { steamId: "76561198000000102", name: "Ysolde", dealtCreatures: 9120, dealtPlayers: 450, taken: 3100, kills: 77, playerKills: 1, deaths: 1 },
    { steamId: "76561198000000103", name: "Corvin", dealtCreatures: 1200, dealtPlayers: 0, taken: 980, kills: 9, playerKills: 0, deaths: 0 },
  ].map((r) => ({ ...r, since }));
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
    tallyTopic: () => ({ at: Date.now(), since, rows: JSON.parse(JSON.stringify(rows)) }),
  });
  // the players op and the state push carry the new fields: a user group with its rights, the second player in a team with a power on
  const list = W.playerList.bind(w);
  W.playerList = () => list().map((p: Any, i: number) => ({
    ...p, userGroupId: i === 0 ? 2 : 1, rights: i === 0 ? ["kickBan", "accessInventories", "editBase", "editWorld", "extendBase"] : ["editBase"],
    ...(i === 1 ? { team: { id: "t-ember", name: "Ember Guard", color: "#e5530a", leader: true }, powers: { god: true, aura: true } } : {}),
  }));
}
