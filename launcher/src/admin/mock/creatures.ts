// The browser mock's creature ops (on MockWorld): creature_status, _catalog,
// _near, _inspect, _set, _ai, _reset, _spawn, _variants, _command with the shapes Kiln.Admin's Ops.Creatures.cs answers.
// Synthetic content only (the fixture's "Creature A..." templates); creatures appear when spawned.
import type { MockWorld } from "./world";
import { OpError, spawnCount } from "./world";

type Obj = Record<string, unknown>;
// eslint-disable-next-line @typescript-eslint/no-explicit-any
type Any = any;

const FACTIONS = ["Fogger", "Scavenger", "Wildlife", "Skeleton"];
const FIELDS = ["level", "faction", "scale", "xp", "speed", "damage", "home", "loot-labels", "loot-slots", "loot-off", "feature-on", "feature-off", "arsenal"];
export const CREATURE_OPS = ["creature_status", "creature_catalog", "creature_near", "creature_inspect", "creature_set", "creature_ai", "creature_reset", "creature_spawn", "creature_variants", "creature_command"];
/** Lane B3's spawners, groups and raids (Ops.Spawners.cs, Ops.Raids.cs; Kilnwarden only: the launcher's host never lists
 *  their pages), kept in memory with the server's checks of a creature's name, so the Spawners and Raids pages and
 *  their creature pickers run against the mock. Places are ./stats.ts's. */
export const CREATURE_ADMIN_OPS = ["spawners_list", "spawners_set", "spawners_remove", "spawners_reset", "groups_list", "groups_set", "groups_remove", "raids_list", "raids_set", "raids_remove", "raid_launch", "raid_stop"];

const n = (req: Obj, k: string): number => {
  const v = req[k];
  if (typeof v !== "number" || !Number.isFinite(v)) throw new OpError(`${k} must be a number`);
  return v;
};

interface Mob {
  info: Any;
  base: Any;
  layers: number;
}

/** Adds the creature ops to a MockWorld (called from its constructor). */
export function installCreatures(w: MockWorld) {
  const W = w as unknown as Record<string, unknown> & { ops: string[]; nextEntity: number };
  for (const op of [...CREATURE_OPS, ...CREATURE_ADMIN_OPS]) if (!W.ops.includes(op)) W.ops.push(op);
  const catalog = (w.fx.creatures ?? []).map((c, i) => ({
    // display: the catalog's name or ""; displayName (Kiln 0.2.0-dev.31.35): never empty (the fixture names every template)
    guid: c.guid, name: c.template, display: c.name, displayName: c.name || c.template, kind: i % 5 === 4 ? "wildlife" : "enemy", faction: FACTIONS[i % FACTIONS.length],
    level: 1 + (i % 4) * 5, levelMax: 30, boss: i % 7 === 6, arsenal: null, runtime: false, loaded: true,
  }));
  // Spawn replies contain IDs, but their detailed state is identical apart from ID and position until edited.
  type Batch = { first: number; end: number; info: Any };
  const batches: Batch[] = [];
  const mobs = new Map<number, Mob>();
  const baseInfo = (b: Batch, id: number) => ({ ...b.info, entity: id, home: { ...b.info.home, x: b.info.home.x + (id - b.first) * 2 } });
  const get = (req: Obj): Mob => {
    const id = n(req, "entity");
    const cached = mobs.get(id);
    if (cached) return cached;
    const b = Number.isInteger(id) && batches.find((b) => b.first <= id && id < b.end);
    if (!b) throw new OpError("not a creature");
    const base = baseInfo(b, id);
    const m = { base, info: JSON.parse(JSON.stringify(base)), layers: 0 };
    mobs.set(id, m);
    return m;
  };
  const view = (m: Mob) => JSON.parse(JSON.stringify(m.info));
  // ---- spawners, groups, raids: what the server keeps, with its checks of `what`
  const known = (what: unknown) => {
    const w = String(what ?? "").trim();
    if (!catalog.some((c) => c.name === w || c.guid === w)) throw new OpError(`no creature template or variant '${w}'`);
    return w;
  };
  const text = (req: Obj, k: string) => { const v = String(req[k] ?? "").trim(); if (!v) throw new OpError(`${k} required`); return v; };
  const spawners: Any[] = [];
  const groups: Any[] = catalog.length ? [{ name: "Wolf pack", lines: [{ what: catalog[0].name, count: 3, level: null, health: null, damage: null, loot: "game" }] }] : [];
  const raids: Any[] = [];
  let runs: Any[] = [];
  let ids = 0;
  const spawnerRow = (s: Any) => ({ ...s, pos: s.place ? null : { x: s.x, y: s.y, z: s.z }, status: { id: s.id, alive: 0, active: false, nextRespawnAt: null, error: null } });
  const groupRow = (g: Any) => ({ ...g, size: g.lines.reduce((a: number, l: Any) => a + l.count, 0) });
  const raidsList = () => ({ raids: raids.map((r) => ({ ...r, nextAt: null, waiting: false, running: runs.find((x) => x.raid === r.id)?.run ?? null })), active: runs, recent: [] });
  Object.assign(W, {
    op_spawners_list: () => spawners.map(spawnerRow),
    op_spawners_set: (req: Obj) => {
      const { op: _op, ...s } = req as Any;
      s.name = text(req, "name");
      s.what = known(req.what);
      s.id ??= `sp-${++ids}`;
      const i = spawners.findIndex((x) => x.id === s.id);
      if (i >= 0) spawners[i] = s; else spawners.push(s);
      return spawners.map(spawnerRow);
    },
    op_spawners_remove: (req: Obj) => { const i = spawners.findIndex((x) => x.id === req.id); if (i >= 0) spawners.splice(i, 1); return spawners.map(spawnerRow); },
    op_spawners_reset: () => spawners.map(spawnerRow),
    op_groups_list: () => groups.map(groupRow),
    op_groups_set: (req: Obj) => {
      const name = text(req, "name");
      const lines = Array.isArray(req.lines) ? (req.lines as Any[]) : [];
      if (!lines.length) throw new OpError("each line is {what, count, level?, health?, damage?, loot?}");
      const g = { name, lines: lines.map((l) => ({ level: null, health: null, damage: null, loot: "game", ...l, what: known(l.what), count: n(l, "count") })) };
      const i = groups.findIndex((x) => x.name === name);
      if (i >= 0) groups[i] = g; else groups.push(g);
      return groups.map(groupRow);
    },
    op_groups_remove: (req: Obj) => { const i = groups.findIndex((x) => x.name === req.name); if (i >= 0) groups.splice(i, 1); return groups.map(groupRow); },
    op_raids_list: () => raidsList(),
    op_raids_set: (req: Obj) => {
      const { op: _op, ...r } = req as Any;
      r.name = text(req, "name");
      if (!groups.some((g) => g.name === r.group)) throw new OpError(`no group '${String(r.group)}'`);
      r.id ??= `raid-${++ids}`;
      const raid = { zone: null, place: null, everyMinutes: null, ...r };
      const i = raids.findIndex((x) => x.id === raid.id);
      if (i >= 0) raids[i] = raid; else raids.push(raid);
      // a raid on a calm zone is kept, with a warning (Kiln.Admin Ops.Raids.cs, 0.2.0-dev.32.1)
      const calm = raid.zone ? (w.zones as Any[]).find((z) => z.name.toLowerCase() === String(raid.zone).toLowerCase() && z.calm) : null;
      return calm ? { ...raidsList(), warning: `zone '${calm.name}' is a calm zone: the raid's creatures leave the players inside it alone` } : raidsList();
    },
    op_raids_remove: (req: Obj) => { const i = raids.findIndex((x) => x.id === req.id); if (i >= 0) raids.splice(i, 1); return raidsList(); },
    op_raid_launch: (req: Obj) => {
      const raid = raids.find((x) => x.id === req.id);
      const group = groups.find((g) => g.name === (raid?.group ?? req.group));
      if (!group) throw new OpError("no such raid or group");
      const total = groupRow(group).size;
      const now = Date.now();
      const run = {
        run: `run-${++ids}`, raid: raid?.id ?? null, name: raid?.name ?? group.name, group: group.name, target: String(raid?.zone ?? raid?.place ?? req.zone ?? req.place ?? ""),
        pos: { x: 0, y: 0, z: 0 }, phase: "warning", startsAt: now + 30_000, endsAt: now + 15 * 60_000, alive: 0, pending: total, total, killed: 0, failed: 0, error: null, endReason: null, endedAt: null,
      };
      runs.push(run);
      return run;
    },
    op_raid_stop: (req: Obj) => { runs = req.id ? runs.filter((x) => x.run !== req.id && x.raid !== req.id) : []; return raidsList(); },
  });
  Object.assign(W, {
    op_creature_status: () => ({
      slots: true, aiHooks: true, readyBit: true, arsenals: true, reflection: true, commands: true, marks: true, labReady: false,
      catalog: catalog.length, catalogLoaded: catalog.length, engineCreaturesMissing: 0, arsenalCount: 12, entities: batches.reduce((n, b) => n + (b.end - b.first), 0),
      layers: [...mobs.values()].reduce((a, m) => a + m.layers, 0), privateCopies: 0, pendingFree: 0, stateChanges: 0,
      eventsDelivered: 0, eventsDropped: 0, commandsSent: 0, marksWritten: 0, copyReads: 0,
    }),
    op_creature_catalog: (req: Obj) => {
      const f = typeof req.filter === "string" ? req.filter.toLowerCase() : "";
      const k = typeof req.kind === "string" ? req.kind : "";
      return catalog.filter((c) => (!f || c.name.toLowerCase().includes(f) || c.display.toLowerCase().includes(f)) && (!k || c.kind === k));
    },
    op_creature_near: (req: Obj) => {
      const at = { x: n(req, "x"), y: n(req, "y"), z: n(req, "z") };
      const r = n(req, "radius");
      const near: { info: Any; d: number }[] = [];
      const consider = (info: Any) => {
        const d = Math.hypot(info.home.x - at.x, info.home.y - at.y, info.home.z - at.z);
        if (d <= r) near.push({ info, d });
      };
      // Edited homes may lie outside their original batch's bounds.
      for (const m of mobs.values()) consider(m.info);
      for (const b of batches) {
        const from = Math.max(0, Math.ceil((at.x - r - b.info.home.x) / 2));
        const to = Math.min(b.end - b.first - 1, Math.floor((at.x + r - b.info.home.x) / 2));
        for (let i = from; i <= to; i++) if (!mobs.has(b.first + i)) consider(baseInfo(b, b.first + i));
      }
      return near.sort((a, b) => a.d - b.d || a.info.entity - b.info.entity).map((v) => JSON.parse(JSON.stringify(v.info)));
    },
    op_creature_inspect: (req: Obj) => view(get(req)),
    op_creature_set: (req: Obj) => {
      const m = get(req);
      const f = String(req.field ?? "").toLowerCase();
      const v = req.value;
      const num = () => { const x = Number(v); if (!Number.isFinite(x)) throw new OpError(`bad value '${String(v)}'`); return x; };
      switch (f) {
        case "level": m.info.level = Math.round(num()); break;
        case "faction": if (!FACTIONS.includes(String(v))) throw new OpError(`unknown faction '${String(v)}'`); m.info.faction = String(v); break;
        case "scale": m.info.scale = num(); break;
        case "xp": m.info.xp = num(); break;
        case "speed": m.info.speed = num(); break;
        case "damage": m.info.damage = num(); break;
        case "home": { const p = v as Any; m.info.home = { x: Number(p?.x), y: Number(p?.y), z: Number(p?.z) }; break; }
        case "loot-off": m.info.loot.disabled = v === true || v === "true" || v === "on"; break;
        case "feature-off": m.info.features.disabled = String(v); break;
        case "feature-on": m.info.features.enabled = String(v); break;
        default:
          if (!f.startsWith("resist:") && !FIELDS.includes(f)) throw new OpError(`unknown field '${f}' (${FIELDS.join(", ")}, resist:<kind>)`);
      }
      m.layers++;
      m.info.layers = m.layers;
      return view(m);
    },
    op_creature_ai: (req: Obj) => {
      get(req);
      const path = String(req.path ?? "");
      if (!path.includes(".")) throw new OpError(`entity: Ai.Get ${path}: invalid argument or value`);
      return { path, value: req.value !== undefined ? String(req.value) : "12", private: req.value !== undefined };
    },
    op_creature_reset: (req: Obj) => {
      const m = get(req);
      const k = m.layers;
      m.info = JSON.parse(JSON.stringify(m.base));
      m.layers = 0;
      return { reset: k };
    },
    op_creature_spawn: (req: Obj) => {
      const what = String(req.what ?? "");
      const t = catalog.find((c) => c.name === what || c.guid === what);
      if (!t) throw new OpError(`no creature template or variant '${what}'`);
      const count = spawnCount(req);
      // {place} instead of a spot: the mock keeps places elsewhere (./stats.ts), so any spot stands for it
      const at = typeof req.place === "string" ? { x: 0, y: 0, z: 0 } : { x: n(req, "x"), y: n(req, "y"), z: n(req, "z") };
      const first = W.nextEntity, end = first + count;
      // Count the JSON array bytes by digit width before allocating IDs. A response larger than the KAP
      // server frame cannot reach the picker, regardless of how much memory the mock has.
      let bytes = new TextEncoder().encode(JSON.stringify({ what, entities: [] })).length + count - 1;
      for (let id = first; id < end;) {
        const digits = String(id).length, next = Math.min(end, 10 ** digits);
        bytes += (next - id) * digits;
        id = next;
      }
      if (bytes > (w.fx.limits?.maxFrame ?? (16 << 20))) throw new OpError("creature ID reply exceeds the KAP frame limit");
      const info = {
        template: t.guid, templateName: t.name, displayName: t.displayName, kind: t.kind, hasAi: true, state: "Idle", awarenessState: 0, awareness: 0,
        faction: t.faction, level: t.level, levelMax: t.levelMax, health: 500, healthMax: 500, scale: 1, xp: 1, speed: 1, damage: 1,
        features: { template: "Move, Rotate, Patrol, Combat", enabled: "None", disabled: "None" }, target: null, guard: null,
        home: at, loot: { labels: null, min: 1, max: 3, disabled: false },
        dead: false, ready: true, forcedReady: false, layers: 0, privateCopies: 0,
      };
      const ids = Array.from({ length: count }, (_, i) => first + i);
      batches.push({ first, end, info });
      W.nextEntity = end;
      return { what, entities: ids };
    },
    op_creature_variants: () => ({ variants: [], spawnRules: [] }),
    op_creature_command: (req: Obj) => {
      const m = get(req);
      const a = String(req.action ?? "");
      if (!["attack", "guard", "stopguard", "stay", "heal", "moveto"].includes(a)) throw new OpError("action: attack, guard, stopguard, stay, heal or moveto");
      if (a === "moveto") m.info.home = { x: n(req, "x"), y: n(req, "y"), z: n(req, "z") };
      if (a === "attack" || a === "guard") m.info.target = n(req, "target");
      m.info.state = a === "attack" ? "Combat" : a === "guard" ? "Guard" : m.info.state;
      return { entity: m.info.entity, action: a, sent: true };
    },
  });
}
