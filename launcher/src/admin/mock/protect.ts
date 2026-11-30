// The browser mock's bases and PvP mode (Kiln.Admin Ops.Bases.cs, Ops.Pvp.cs; Kilnwarden only, as ./stats.ts says of
// its ops: the mock serves them to every host on purpose). A little of each, for the map, the Zones page's presets and
// the Bases page's altars: the fixture's altars_list as two bases, each altar line with the pos, level and name
// bases_list carries since 0.2.0-dev.32's next patch (matched by entity; none where altars_list is not served), and a
// PvP mode that starts off. The Teams and Bases pages' other ops are a test fixture's (tests/fixtures/protectMock.ts).
import type { MockWorld } from "./world";
import { OpError } from "./world";

type Obj = Record<string, unknown>;
// eslint-disable-next-line @typescript-eslint/no-explicit-any
type Any = any;

export const PROTECT_MOCK_OPS = ["pvp_get", "pvp_set"];
const PVP_MODES = ["off", "everywhere", "arenas"];
const clone = <T,>(v: T): T => JSON.parse(JSON.stringify(v)) as T;

/** Adds bases_list (with the altar lines' pos, level and name) and pvp_get / pvp_set to a MockWorld. */
export function installProtect(w: MockWorld) {
  const W = w as unknown as Record<string, unknown> & { ops: string[]; r: Record<string, Any>; players: Any[] };
  for (const op of PROTECT_MOCK_OPS) if (!W.ops.includes(op)) W.ops.push(op);
  const pvp = { mode: "off", playersMayCreateTeams: true };
  const protect = { on: true, build: true, kinds: ["door", "container"], transfer: true, altar: true, allowAdmins: true };
  // a base is the altars whose build zones belong together (altars_list's `base`); its record is kept by its first altar's id
  const bases = () => {
    const listed = W.ops.includes("altars_list");
    const altars: Any[] = W.r.altars_list?.altars ?? [];
    const keys = [...new Set(altars.map((a) => String(a.base ?? a.id)))];
    return keys.map((key, i) => {
      const mine = altars.filter((a) => String(a.base ?? a.id) === key);
      const edge = (f: (a: Any) => number, pick: (...n: number[]) => number) => pick(...mine.map(f));
      return {
        id: key, present: true, key, name: mine.find((a) => a.name)?.name ?? null,
        // the lines' pos, level and name come from altars_list's rows: without that op (no kiln.build) entity and id only
        altars: mine.map((a) => ({ entity: a.entity, id: a.id, ...(listed ? { pos: a.pos, level: a.level ?? null, ...(a.name ? { name: a.name } : {}) } : {}) })),
        min: { x: edge((a) => a.center.x - a.half.x, Math.min), y: edge((a) => a.center.y - a.half.y, Math.min), z: edge((a) => a.center.z - a.half.z, Math.min) },
        max: { x: edge((a) => a.center.x + a.half.x, Math.max), y: edge((a) => a.center.y + a.half.y, Math.max), z: edge((a) => a.center.z + a.half.z, Math.max) },
        // the first base (two altars) belongs to the mock's team and is protected; the others are open
        team: i === 0 ? "t-ember" : null, players: [], founder: null, zone: null,
        protect: i === 0 ? { ...protect } : { ...protect, on: false, kinds: [] },
      };
    });
  };
  Object.assign(W, {
    op_bases_list: () => clone(bases()),
    op_pvp_get: () => ({
      ...pvp, available: true, reason: null, hostilePairs: 0,
      players: W.players.map((p: Any) => ({ entity: p.entity, steamId: p.steamId, name: p.name, team: null, group: 0, where: "open" })),
    }),
    op_pvp_set: (req: Obj) => {
      if ("mode" in req && !PVP_MODES.includes(String(req.mode))) throw new OpError("mode must be off, everywhere or arenas");
      if (typeof req.mode === "string") pvp.mode = req.mode;
      if (typeof req.playersMayCreateTeams === "boolean") pvp.playersMayCreateTeams = req.playersMayCreateTeams;
      w.say(`pvp ${pvp.mode}`);
      return (W as Any).op_pvp_get();
    },
  });
}
