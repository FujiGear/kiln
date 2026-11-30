// The protection ops (teams, PvP, bases, locked objects, the world's chests near a spot) for the fake KAP server
// (./kapServer.ts `setup`), in memory, with Kiln.Admin's shapes (src/admin/api/protect-admin.ts; Ops.Teams.cs,
// Ops.Protect.cs, Ops.WorldStatus.cs). The mock world itself answers only teams_list and bases_list (a little of each
// for the map); the Teams and Bases pages need the rest, so the specs that draw them install this. Invented content.
import type { MockWorld } from "../../src/admin/mock/world";

type Obj = Record<string, unknown>;
type Any = any; // eslint-disable-line @typescript-eslint/no-explicit-any

export const PROTECT_MOCK_OPS = ["teams_list", "teams_set", "teams_remove", "pvp_get", "pvp_set", "bases_list", "bases_set", "objects_list", "objects_protect", "objects_remove", "chest_label", "world_chests"];

const BRANNOC = "76561198000000101";
const YSOLDE = "76561198000000102";

export function installProtect(world: MockWorld, opts: { chests?: boolean } = {}) {
  const W = world as unknown as Record<string, unknown> & { ops: string[]; players: Any[] };
  for (const op of PROTECT_MOCK_OPS) if (!W.ops.includes(op) && (op !== "world_chests" || opts.chests !== false)) W.ops.push(op);
  let teams: Any[] = [
    { id: "t-ember", name: "Ember Guard", color: "#f76b15", friendlyFire: false, members: [YSOLDE], leaders: [YSOLDE], names: { [YSOLDE]: "Ysolde" }, online: [YSOLDE], createdBy: null },
    { id: "t-tide", name: "Tidewardens", color: "#12a594", friendlyFire: true, members: [BRANNOC], leaders: [], names: { [BRANNOC]: "Brannoc" }, online: [BRANNOC], createdBy: null },
  ];
  const pvp = { mode: "arenas", playersMayCreateTeams: true };
  const protect = { on: true, build: true, kinds: ["door", "container"], transfer: true, altar: true, allowAdmins: true };
  const bases: Any[] = [
    { id: "6f1c2a90-0000-4000-8000-000000000001", present: true, key: "6f1c2a90-0000-4000-8000-000000000001", name: "Brannoc's hall", altars: [{ entity: 5101, id: "6f1c2a90-0000-4000-8000-000000000001" }],
      min: { x: 2800, y: 30, z: 2580 }, max: { x: 2880, y: 70, z: 2650 }, team: "t-tide", players: [], founder: BRANNOC, zone: { id: 3, active: true }, protect: { ...protect } },
    { id: "6f1c2a90-0000-4000-8000-000000000003", present: true, key: "6f1c2a90-0000-4000-8000-000000000003", name: "Ysolde's keep", altars: [{ entity: 5103, id: "6f1c2a90-0000-4000-8000-000000000003" }],
      min: { x: 3330, y: 70, z: 3010 }, max: { x: 3390, y: 100, z: 3080 }, team: null, players: [YSOLDE], founder: YSOLDE, zone: null, protect: { ...protect, on: false, kinds: [] } },
  ];
  let objects: Any[] = [
    { id: "o-1", template: "0c7d1b52-0000-4000-8000-0000000000c1", templateName: "Prop_Storage_T2_Chest_Large", pos: { x: 2841, y: 41, z: 2612 }, entity: 7101, protection: 4,
      deny: ["interact", "loot", "transfer", "break"], team: "t-tide", players: [], slots: null, label: "Guild vault", allowAdmins: true, missingSince: null },
  ];
  const clone = <T,>(v: T): T => JSON.parse(JSON.stringify(v)) as T;
  Object.assign(W, {
    op_teams_list: () => clone(teams),
    op_teams_set: (req: Obj) => {
      const had = teams.find((t) => t.id === req.id);
      const next = { id: had?.id ?? `t-${teams.length + 1}`, name: String(req.name), color: String(req.color ?? "#3e63dd"), friendlyFire: !!req.friendlyFire,
        members: (req.members as string[] | undefined) ?? [], leaders: (req.leaders as string[] | undefined) ?? [], names: had?.names ?? {}, online: [], createdBy: null };
      teams = had ? teams.map((t) => (t === had ? next : t)) : [...teams, next];
      return clone(teams);
    },
    op_teams_remove: (req: Obj) => { teams = teams.filter((t) => t.id !== req.id); return clone(teams); },
    op_pvp_get: () => ({
      ...pvp, available: true, reason: null, hostilePairs: 1,
      players: W.players.map((p: Any, i: number) => ({ entity: p.entity, steamId: p.steamId, name: p.name, team: teams.find((t) => t.members.includes(p.steamId))?.id ?? null, group: i + 1, where: i === 0 ? "open" : "arena" })),
      status: { natives: true, masks: true, areaQueries: true, hostilePairs: 1, hitsMade: 12, reason: null },
    }),
    op_pvp_set: (req: Obj) => { Object.assign(pvp, req.mode ? { mode: req.mode } : {}, "playersMayCreateTeams" in req ? { playersMayCreateTeams: !!req.playersMayCreateTeams } : {}); return (W as Any).op_pvp_get(); },
    op_bases_list: () => clone(bases),
    op_bases_set: (req: Obj) => {
      const b = bases.find((x) => x.key === req.altar);
      if (b) Object.assign(b, "team" in req ? { team: req.team } : {}, req.players ? { players: req.players } : {}, typeof req.founder === "string" ? { founder: req.founder || null } : {}, req.protect ? { protect: { ...b.protect, ...(req.protect as Obj) } } : {});
      return clone(bases);
    },
    op_objects_list: () => clone(objects),
    op_objects_protect: (req: Obj) => {
      objects = [...objects.filter((o) => o.id !== req.id), { id: String(req.id ?? `o-${objects.length + 1}`), template: String(req.template ?? "0c7d1b52-0000-4000-8000-0000000000c2"), templateName: "Prop_Storage_T1_Chest_Small",
        pos: { x: Number(req.x ?? 2850), y: Number(req.y ?? 41), z: Number(req.z ?? 2620) }, entity: (req.entity as number | undefined) ?? null, protection: 5, deny: req.deny ?? [], team: req.team ?? null,
        players: req.players ?? [], slots: req.slots ?? null, label: String(req.label ?? ""), allowAdmins: req.allowAdmins !== false, missingSince: null }];
      return clone(objects);
    },
    op_objects_remove: (req: Obj) => { objects = objects.filter((o) => o.id !== req.id); return clone(objects); },
    op_chest_label: (req: Obj) => ({ entity: req.entity, label: req.label }),
    // the world's chests near a spot: four of them, one nobody is near (no entity now)
    op_world_chests: (req: Obj) => {
      const x = Number(req.x), y = Number(req.y), z = Number(req.z);
      const at = (dx: number, dz: number) => ({ x: x + dx, y, z: z + dz });
      return { chests: [
        { lootId: "0x51c0a001", template: "Prop_Loot_T1_Chest_Wooden", position: at(3, 4), loaded: true, entity: 7201, opened: true, looted: true },
        { lootId: "0x51c0a002", template: "Prop_Loot_T2_Chest_Iron", position: at(-9, 12), loaded: true, entity: 7202, opened: false, looted: false },
        { lootId: "0x51c0a003", template: "Prop_Loot_T3_Chest_Gilded", position: at(21, -14), loaded: true, entity: 7203, opened: true, looted: false },
        { lootId: "0x51c0a004", template: "Prop_Loot_T2_Chest_Iron", position: at(-48, 31), loaded: false, entity: null, opened: false, looted: false },
      ] };
    },
  });
}
