// Typed calls, shapes, limits and live topics of Kiln.Admin's creature admin ops (0.2.0-dev.31.33):
// places, persistent spawners, enemy group templates, raids, and creature_spawn's level / health / damage / place.
// Protocol: docs/kiln/launcher/admin-protocol.md section 8 ("Places, spawners, groups and raids").
//
// KILNWARDEN ONLY (owner 2026-11-29, spec section 7 answer 4): these features are for Kilnwarden's panel. The pages
// that use this module (pages/AdminSpawnersPage.tsx, pages/AdminRaidsPage.tsx) are exported through @kiln/admin-ui but
// listed nowhere in the Kiln Launcher: the host gating lives in catalog.ts / index.tsx, from
// CREATURES_ADMIN_PAGES, CREATURES_ADMIN_OPS and CREATURES_ADMIN_TOPICS below (catalog.ts has its own
// KILNWARDEN_ONLY_PAGES, the host gate; these lists feed it).
import { useEffect, useMemo, useState } from "react";
import { adminTransport, onAdminTopic, useAdminCaller, useAdminServerId, useAdminState, type AdminCall, type AdminPos } from "../../api/admin";
import type { Json, ServerId } from "../../api/shared";

// ---------------------------------------------------------------- what Kilnwarden's host registers

/** The creature admin pages, by route segment: Kilnwarden only, never in the launcher's own page list. */
export const CREATURES_ADMIN_PAGES = ["spawners", "raids"] as const;

/** The creature admin ops (all new in 0.2.0-dev.31.33 apart from creature_spawn, which gained fields). */
export const CREATURES_ADMIN_OPS = [
  "places_list", "places_set", "places_remove",
  "spawners_list", "spawners_set", "spawners_remove", "spawners_reset",
  "groups_list", "groups_set", "groups_remove",
  "raids_list", "raids_set", "raids_remove", "raid_launch", "raid_stop",
] as const;
export type CreaturesAdminOp = (typeof CREATURES_ADMIN_OPS)[number];

/** The creature admin's KAP data topics. */
export const CREATURES_ADMIN_TOPICS = ["spawners", "raids"] as const;

// ---------------------------------------------------------------- limits (the server checks the same; Ops.*.cs)

// Numeric ceilings below are the server's Int32 fields/collection counts or the Float64 representation, not policy caps.
const INT32_MAX = 2 ** 31 - 1;
export const LIMITS = {
  nameMax: 48,
  noteMax: 256,
  places: 128,
  spawners: INT32_MAX,
  groups: INT32_MAX,
  groupLines: INT32_MAX,
  raids: INT32_MAX,
  count: { min: 1, max: INT32_MAX },
  summonCount: { min: 1, max: INT32_MAX },
  /** A creature's level: a whole number from 1, with no upper end of Kiln's (since 0.2.0-dev.32.17; the game keeps a
   *  creature at most at its template's Level_Max, Kiln.Admin CreatureOrders.Level). Health and damage are factors
   *  above 0 (1 = the game's), with no ends of Kiln's either: only 0, below and not-a-number mean nothing. */
  level: { min: 1 },
  respawnSeconds: { min: 0, max: INT32_MAX, default: 300 },
  radius: { min: 0, max: Number.MAX_VALUE, default: 128 },
  spread: { min: 0, max: Number.MAX_VALUE, default: 4 },
  everyMinutes: { min: 0, max: INT32_MAX },
  warnSeconds: { min: 0, max: INT32_MAX, default: 30 },
  aliveInAll: INT32_MAX,
  raidMinutes: 15,
} as const;

// ---------------------------------------------------------------- shapes

export interface Place {
  name: string;
  pos: AdminPos;
  note: string;
}

/** "game": the template's own loot; "none": no loot; else a loot label collection's GUID. */
export type Loot = "game" | "none" | (string & {});

export interface SpawnerInput {
  id?: string;
  name: string;
  what: string;
  place?: string | null;
  x?: number;
  y?: number;
  z?: number;
  count: number;
  level?: number | null;
  health?: number | null;
  damage?: number | null;
  respawnSeconds: number;
  radius: number;
  spread?: number;
  enabled: boolean;
}

export interface SpawnerStatus {
  id: string;
  alive: number;
  /** a player is within the radius now */
  active: boolean;
  /** Unix milliseconds of the next respawn, or null */
  nextRespawnAt: number | null;
  error: string | null;
}

export interface Spawner extends Required<Omit<SpawnerInput, "x" | "y" | "z" | "place">> {
  place: string | null;
  x?: number;
  y?: number;
  z?: number;
  /** where it stands now (its place's position), or null when the place is gone */
  pos: AdminPos | null;
  status: SpawnerStatus;
}

export interface SpawnersTopic {
  at: number;
  alive: number;
  spawners: SpawnerStatus[];
}

export interface GroupLine {
  what: string;
  count: number;
  level?: number | null;
  health?: number | null;
  damage?: number | null;
  loot: Loot;
}

export interface Group {
  name: string;
  lines: GroupLine[];
  /** creatures in all lines (answers only) */
  size?: number;
}

export interface RaidInput {
  id?: string;
  name: string;
  group: string;
  zone?: string | null;
  place?: string | null;
  /** null: no schedule (launched by hand only) */
  everyMinutes?: number | null;
  onlyWhenOccupied: boolean;
  warnSeconds: number;
  enabled: boolean;
}

export interface Raid extends Required<Omit<RaidInput, "zone" | "place" | "everyMinutes">> {
  zone: string | null;
  place: string | null;
  everyMinutes: number | null;
  /** Unix ms of the next scheduled run, or null */
  nextAt: number | null;
  /** due, but nobody is inside its target */
  waiting: boolean;
  /** the run id while it runs */
  running: string | null;
}

export type RaidPhase = "warning" | "spawning" | "fighting" | "over";

export interface RaidRun {
  run: string;
  /** the saved raid's id, null for a launch of a group */
  raid: string | null;
  name: string;
  group: string;
  target: string;
  pos: AdminPos;
  phase: RaidPhase;
  /** Unix ms: when the creatures come (after the warning) */
  startsAt: number;
  /** Unix ms: when it ends at the latest */
  endsAt: number;
  alive: number;
  pending: number;
  total: number;
  killed: number;
  failed: number;
  error: string | null;
  endReason: string | null;
  endedAt: number | null;
}

export interface RaidsList {
  raids: Raid[];
  active: RaidRun[];
  recent: RaidRun[];
  /** raids_set only (0.2.0-dev.32.1): the raid was kept, with this to say (its zone is a calm zone) */
  warning?: string;
}

export interface RaidsTopic {
  at: number;
  alive: number;
  active: RaidRun[];
}

export type RaidLaunchArgs =
  | { id: string; warnSeconds?: number }
  | { group: string; zone?: string; place?: string; name?: string; warnSeconds?: number };

export interface CreatureSpawnArgs {
  what: string;
  x?: number;
  y?: number;
  z?: number;
  place?: string;
  count?: number;
  level?: number;
  health?: number;
  damage?: number;
}

export interface CreatureSpawnResult {
  what: string;
  entities: number[];
  level: number | null;
  health: number | null;
  damage: number | null;
}

// ---------------------------------------------------------------- typed calls

const args = (a: object) => a as unknown as Record<string, Json>;

/** Typed calls of the creature admin ops on a server's session (useCreaturesAdmin for the provider's). */
export function creaturesAdmin(call: AdminCall) {
  return {
    placesList: () => call<Place[]>("places_list"),
    placesSet: (p: { name: string; x: number; y: number; z: number; note?: string }) => call<Place[]>("places_set", args(p)),
    placesRemove: (name: string) => call<Place[]>("places_remove", { name }),
    spawnersList: () => call<Spawner[]>("spawners_list"),
    spawnersSet: (s: SpawnerInput) => call<Spawner[]>("spawners_set", args(clean(s))),
    spawnersRemove: (id: string) => call<Spawner[]>("spawners_remove", { id }),
    /** one spawner, or (no id) every spawner, starts over */
    spawnersReset: (id?: string) => call<Spawner[]>("spawners_reset", id ? { id } : {}),
    groupsList: () => call<Group[]>("groups_list"),
    groupsSet: (g: Group) => call<Group[]>("groups_set", args({ name: g.name, lines: g.lines.map(clean) })),
    groupsRemove: (name: string) => call<Group[]>("groups_remove", { name }),
    raidsList: () => call<RaidsList>("raids_list"),
    raidsSet: (r: RaidInput) => call<RaidsList>("raids_set", args(clean(r))),
    raidsRemove: (id: string) => call<RaidsList>("raids_remove", { id }),
    raidLaunch: (a: RaidLaunchArgs) => call<RaidRun>("raid_launch", args(a)),
    /** a run id or a raid id; none: every running raid */
    raidStop: (id?: string) => call<RaidsList>("raid_stop", id ? { id } : {}),
    creatureSpawn: (a: CreatureSpawnArgs) => call<CreatureSpawnResult>("creature_spawn", args(clean(a))),
  };
}
export type CreaturesAdmin = ReturnType<typeof creaturesAdmin>;

export function useCreaturesAdmin(serverId?: ServerId): CreaturesAdmin {
  const call = useAdminCaller(serverId);
  return useMemo(() => creaturesAdmin(call), [call]);
}

/** Without null / undefined members (the server reads a missing key as "the game's" / the default). */
function clean<T extends object>(o: T): T {
  return Object.fromEntries(Object.entries(o).filter(([, v]) => v !== null && v !== undefined)) as T;
}

// ---------------------------------------------------------------- checks before sending (texts are the caller's)

/** `min`/`max`: the range (either end may be missing); `above`: the value must be more than this. */
export type Problem = { field: string; min?: number; max?: number; above?: number } | null;

const within = (v: number | null | undefined, r: { min: number; max: number }) => v == null || (Number.isFinite(v) && v >= r.min && v <= r.max);
const whole = (v: number | null | undefined) => v == null || Number.isInteger(v);

/** The first field of a name that is out of the rules (1-48 characters, no control characters). */
export function nameProblem(name: string, field = "name"): Problem {
  const n = name.trim();
  // eslint-disable-next-line no-control-regex
  return n.length < 1 || n.length > LIMITS.nameMax || /[\u0000-\u001f\u007f]/.test(n) ? { field, max: LIMITS.nameMax } : null;
}

const positive = (v: number | null | undefined) => v == null || (Number.isFinite(v) && v > 0);

/** Level, health and damage: only what means nothing (a level that is not a whole number from 1, a factor of 0 or
 *  below, not a number); Kiln.Admin refuses the same and takes any other value (since 0.2.0-dev.32.17). */
export function factorsProblem(o: { level?: number | null; health?: number | null; damage?: number | null }): Problem {
  if (!within(o.level, { min: LIMITS.level.min, max: Infinity }) || !whole(o.level)) return { field: "level", ...LIMITS.level };
  if (!positive(o.health)) return { field: "health", above: 0 };
  if (!positive(o.damage)) return { field: "damage", above: 0 };
  return null;
}

export function spawnerProblem(s: SpawnerInput): Problem {
  return nameProblem(s.name) ?? (s.what.trim() ? null : { field: "what" })
    ?? (s.place ? nameProblem(s.place, "place") : [s.x, s.y, s.z].every((v) => typeof v === "number" && Number.isFinite(v)) ? null : { field: "where" })
    ?? (within(s.count, LIMITS.count) && whole(s.count) ? null : { field: "count", ...LIMITS.count })
    ?? factorsProblem(s)
    ?? (within(s.respawnSeconds, LIMITS.respawnSeconds) && whole(s.respawnSeconds) ? null : { field: "respawnSeconds", ...LIMITS.respawnSeconds })
    ?? (within(s.radius, LIMITS.radius) ? null : { field: "radius", ...LIMITS.radius })
    ?? (within(s.spread, LIMITS.spread) ? null : { field: "spread", ...LIMITS.spread });
}

export function groupProblem(g: Group): Problem {
  const n = nameProblem(g.name);
  if (n) return n;
  if (g.lines.length < 1 || g.lines.length > LIMITS.groupLines) return { field: "lines", min: 1, max: LIMITS.groupLines };
  for (const l of g.lines) {
    if (!l.what.trim()) return { field: "what" };
    if (!within(l.count, LIMITS.count) || !whole(l.count)) return { field: "count", ...LIMITS.count };
    const f = factorsProblem(l);
    if (f) return f;
    if (l.loot !== "game" && l.loot !== "none" && !/^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i.test(l.loot)) return { field: "loot" };
  }
  return null;
}

export function raidProblem(r: RaidInput): Problem {
  return nameProblem(r.name) ?? nameProblem(r.group, "group")
    ?? (!!r.zone !== !!r.place ? null : { field: "target" })
    ?? (r.everyMinutes == null || (within(r.everyMinutes, LIMITS.everyMinutes) && whole(r.everyMinutes)) ? null : { field: "everyMinutes", ...LIMITS.everyMinutes })
    ?? (within(r.warnSeconds, LIMITS.warnSeconds) && whole(r.warnSeconds) ? null : { field: "warnSeconds", ...LIMITS.warnSeconds });
}

// ---------------------------------------------------------------- live topics

// one KAP subscription per session and topic, however many components listen
const subs = new Map<string, number>();

/** The latest push of a data topic ("spawners", "raids") while the component is mounted; null until the first push,
 *  and always null when the server does not offer the topic (then poll the list op instead). */
export function useAdminTopic<T>(topic: (typeof CREATURES_ADMIN_TOPICS)[number], serverId?: ServerId): T | null {
  const id = useAdminServerId(serverId);
  const st = useAdminState(id);
  const session = st.status === "ready" ? st.session : null;
  const offered = !!session?.topics.includes(topic);
  const [data, setData] = useState<T | null>(null);
  useEffect(() => {
    setData(null);
    if (!session || !offered) return;
    const transport = adminTransport();
    if (!transport) return;
    const key = `${session.session}\u0000${topic}`;
    const n = subs.get(key) ?? 0;
    subs.set(key, n + 1);
    if (n === 0) transport.subscribe(session.session, topic).catch(() => subs.delete(key));
    const off = onAdminTopic((sid, t, d) => {
      if (sid === id && t === topic && d && typeof d === "object") setData(d as T);
    });
    return () => {
      off();
      const left = (subs.get(key) ?? 1) - 1;
      if (left > 0) subs.set(key, left);
      else {
        subs.delete(key);
        transport.unsubscribe(session.session, topic).catch(() => undefined);
      }
    };
  }, [id, session, offered, topic]);
  return data;
}

/** A list's status rows with the newer ones of a topic push laid over them (by id). */
export function withLive<S extends { id: string; status: SpawnerStatus }>(list: S[] | undefined, live: SpawnersTopic | null): S[] {
  if (!list) return [];
  if (!live) return list;
  const by = new Map(live.spawners.map((s) => [s.id, s]));
  return list.map((s) => (by.has(s.id) ? { ...s, status: by.get(s.id)! } : s));
}
