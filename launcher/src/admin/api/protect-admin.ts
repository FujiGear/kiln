// Typed calls, shapes, limits and checks of Kiln.Admin's teams, PvP, bases and protection ops (0.2.0-dev.31.33):
// teams with leaders (and the /team chat commands), PvP off / everywhere / arenas with safe zones, protected bases,
// private doors, stations, altars, chests and beds, locked single objects and chest labels; the zones' new fields.
// Protocol: docs/kiln/launcher/admin-protocol.md section 9 ("Teams, PvP, bases and protected objects").
//
// KILNWARDEN ONLY (owner 2026-11-29, spec section 7 answer 4): the pages that use this module (pages/AdminTeamsPage.tsx,
// pages/AdminBasesPage.tsx) and the Zones page's new fields are for Kilnwarden's panel. They are exported through
// @kiln/admin-ui but listed nowhere in the Kiln Launcher: the host gating lives in catalog.ts / index.tsx, from
// PROTECT_ADMIN_PAGES, PROTECT_ADMIN_OPS below, and setProtectFeaturesShown(true), which only Kilnwarden's web entry calls
// (the Zones page then shows kinds, safe/arena and base zones; the launcher's Zones page stays as it was).
import { useMemo } from "react";
import { useAdminCaller, useHasOp, type AdminCall, type AdminPos } from "../../api/admin";
import type { Json, ServerId } from "../../api/shared";

// ---------------------------------------------------------------- what Kilnwarden's host registers

/** The protection admin pages, by route segment: Kilnwarden only, never in the launcher's own page list. */
export const PROTECT_ADMIN_PAGES = ["teams", "bases"] as const;

/** The protection ops, all new in 0.2.0-dev.31.33 (zones_add and zones_list gained fields; they stay where they are). */
export const PROTECT_ADMIN_OPS = [
  "teams_list", "teams_set", "teams_remove", "teams_member",
  "pvp_get", "pvp_set",
  "bases_list", "bases_set",
  "objects_list", "objects_protect", "objects_remove",
  "chest_label",
] as const;
export type ProtectAdminOp = (typeof PROTECT_ADMIN_OPS)[number];

/** For Kilnwarden's KapPolicy: views (the *_list ops, pvp_get) Moderator, writes Admin, and these writes
 *  SENSITIVE: they turn PvP on or off, or raise or lower a base's or an object's protection (spec section 5;
 *  objects_remove too, as removing a protected object lowers its protection). teams_member's field is `action`, not `op`. */
export const PROTECT_SENSITIVE_OPS: readonly ProtectAdminOp[] = ["pvp_set", "bases_set", "objects_protect", "objects_remove"];

let featuresShown = false;
/** Kilnwarden's web entry turns this on: the Zones page then shows the kinds, safe/arena and base fields. */
export function setProtectFeaturesShown(on: boolean) {
  featuresShown = on;
}
/** The new zone fields are shown: the host asked for them and the server has the protection ops. */
export function useProtectFeatures(serverId?: ServerId): boolean {
  const has = useHasOp(serverId ?? "bases_list", serverId ? "bases_list" : undefined);
  return featuresShown && has;
}

// ---------------------------------------------------------------- limits (the server checks the same; Ops.*.cs)

export const LIMITS = {
  nameMax: 48,
  teams: 2 ** 31 - 1, // managed collection count, not an admin quota
  members: 64,
  objects: 2 ** 31 - 1, // managed collection count, not an admin quota
  labelMax: 64,
  /** chest_label: the game's Rename field (Items.ContainerNameMaxChars) */
  chestLabelMax: 64,
  inviteMinutes: 5,
  zoneOwners: 64,
} as const;

export const PVP_MODES = ["off", "everywhere", "arenas"] as const;
export type PvpMode = (typeof PVP_MODES)[number];

/** Host kinds a zone or a base can make private (InteractionKinds). */
export const KINDS = ["container", "door", "station", "altar", "bed", "switch", "portal", "npc", "creature", "other"] as const;
export type Kind = (typeof KINDS)[number];
/** What a protected base makes private when protection is first turned on. */
export const BASE_DEFAULT_KINDS: Kind[] = ["door", "station", "altar", "container", "bed"];
/** The kinds the Bases page offers (each a checkbox). */
export const BASE_KINDS: Kind[] = ["door", "station", "altar", "container", "bed", "switch", "portal"];

/** Zone actions since 0.2.0-dev.31.33 (the Zones page's older list plus transfer and altar). */
export const ZONE_ACTIONS = ["build", "break", "terraform", "interact", "loot", "craft", "spawn", "transfer", "altar"] as const;
/** What a lock can refuse. */
export const OBJECT_DENY = ["interact", "loot", "transfer", "break", "altar", "craft"] as const;
export type ObjectDeny = (typeof OBJECT_DENY)[number];
export const OBJECT_DEFAULT_DENY: ObjectDeny[] = ["interact", "loot", "transfer", "break"];

// ---------------------------------------------------------------- shapes

export interface Team {
  id: string;
  name: string;
  /** "#rrggbb" */
  color: string;
  friendlyFire: boolean;
  /** SteamID64s, in the order they joined */
  members: string[];
  leaders: string[];
  /** SteamID64 -> the last name seen */
  names: Record<string, string>;
  /** members online now */
  online: string[] | null;
  /** the player who made it with /team create; null: made on this page */
  createdBy: string | null;
}

export interface TeamInput {
  id?: string;
  name: string;
  color?: string;
  friendlyFire?: boolean;
  members?: string[];
  leaders?: string[];
}

export type TeamMemberAction = "add" | "remove" | "lead" | "unlead";

export interface PvpPlayer {
  entity: number;
  steamId: string;
  name: string;
  team: string | null;
  /** the hostility group (0: none: PvP does not reach them now) */
  group: number;
  where: "open" | "safe" | "arena";
}

export interface PvpState {
  mode: PvpMode;
  playersMayCreateTeams: boolean;
  /** Kiln.PlayerHostility works on this server */
  available: boolean;
  reason: string | null;
  hostilePairs: number;
  players: PvpPlayer[];
  status?: { natives: boolean; masks: boolean; areaQueries: boolean; hostilePairs: number; hitsMade: number; reason: string | null };
}

export interface BaseProtect {
  on: boolean;
  /** strangers may not build, dismantle or terraform */
  build: boolean;
  kinds: Kind[];
  /** strangers may not move items into or out of private containers */
  transfer: boolean;
  /** strangers may not use the Flame Altar's actions */
  altar: boolean;
  allowAdmins: boolean;
}

export interface Base {
  /** the base's id now (null when the base is not there: present false) */
  id: string | null;
  present: boolean;
  /** the altar id its record is kept by (bases_set's altar) */
  key: string;
  /** its Flame Altars; since 0.2.0-dev.32.1 each also has altars_list's pos, level (null: not known) and
   *  name (when a player named it), where Kiln.Admin reads them (kiln.build) */
  altars: { entity: number | null; id: string; pos?: AdminPos | null; level?: number | null; name?: string | null }[];
  min?: AdminPos;
  max?: AdminPos;
  /** the name a player gave its (first) Flame Altar */
  name?: string | null;
  team: string | null;
  players: string[];
  founder: string | null;
  protect: BaseProtect;
  zone: { id: number; active: boolean } | null;
  storage?: number;
  stations?: number;
}

export interface BaseSetArgs {
  altar: string;
  /** null clears; absent keeps */
  team?: string | null;
  players?: string[];
  /** a SteamID64, or "" to clear */
  founder?: string;
  protect?: Partial<BaseProtect>;
}

export interface LockedObject {
  id: string;
  template: string;
  templateName: string | null;
  pos: AdminPos;
  /** the entity now; null while it is not found (missing) */
  entity: number | null;
  protection: number | null;
  deny: ObjectDeny[];
  team: string | null;
  players: string[];
  slots: number[] | null;
  label: string;
  allowAdmins: boolean;
  /** Unix ms since it was not found */
  missingSince: number | null;
}

export type ObjectProtectArgs = ({ entity: number } | { template: string; x: number; y: number; z: number }) & {
  id?: string;
  deny?: ObjectDeny[];
  team?: string;
  players?: string[];
  slots?: number[];
  label?: string;
  allowAdmins?: boolean;
};

/** zones_add's fields since 0.2.0-dev.31.33 (on top of name, x, y, z, radius, deny, owners, allowAdmins), and the zone
 *  effects of 0.2.0-dev.32.1 (heal, calm). On a zone that is there already, a key the request leaves out keeps
 *  what the zone had; null clears it. */
export interface ZoneExtra {
  kinds?: Kind[] | null;
  /** a safe zone (no PvP inside, whatever the mode) or a PvP zone ("arena": players can fight inside when PvP is set to PvP zones only) */
  pvp?: "safe" | "arena" | null;
  /** an altar id: the zone follows that base's box (x, y, z and radius are then not needed) */
  base?: string | null;
  /** percent of their maximum health the players inside regain every 2 s (1 to 25); null: none. Only where
   *  gameplay_status.zoneEffects lists "heal" */
  heal?: number | null;
  /** enemies leave the players inside alone. Only where gameplay_status.zoneEffects lists "calm" */
  calm?: boolean;
}

/** What zones_list adds to a zone's own fields. */
export interface ZoneShown {
  /** a base zone's base is there now */
  baseFound?: boolean | null;
  shape?: "sphere" | "box";
  min?: AdminPos | null;
  max?: AdminPos | null;
  /** a box's sides (full lengths: x east-west, y the height, z north-south; a base zone's: its box's); null for a
   *  sphere (0.2.0-dev.32.3; absent on an older Kiln.Admin) */
  size?: AdminPos | null;
  /** the zone is calm and calm works here now (false on a zone that is not calm) */
  calmActive?: boolean;
  /** why a calm zone's calmActive is false; null otherwise */
  calmReason?: string | null;
}

// ---------------------------------------------------------------- typed calls

const args = (a: object) => a as unknown as Record<string, Json>;

/** Typed calls of the protection ops on a server's session (useProtectAdmin for the provider's). */
export function protectAdmin(call: AdminCall) {
  return {
    teamsList: () => call<Team[]>("teams_list"),
    teamsSet: (t: TeamInput) => call<Team[]>("teams_set", args(clean(t))),
    teamsRemove: (id: string) => call<Team[]>("teams_remove", { id }),
    /** the field is "action": "op" is the request's own op name in KAP */
    teamsMember: (team: string, steamId: string, action: TeamMemberAction) => call<Team[]>("teams_member", { team, steamId, action }),
    pvpGet: () => call<PvpState>("pvp_get"),
    pvpSet: (s: { mode?: PvpMode; playersMayCreateTeams?: boolean }) => call<PvpState>("pvp_set", args(clean(s))),
    basesList: () => call<Base[]>("bases_list"),
    basesSet: (b: BaseSetArgs) => call<Base[]>("bases_set", args(b)),
    objectsList: () => call<LockedObject[]>("objects_list"),
    objectsProtect: (o: ObjectProtectArgs) => call<LockedObject[]>("objects_protect", args(clean(o))),
    objectsRemove: (id: string) => call<LockedObject[]>("objects_remove", { id }),
    /** the game's own rename ("" clears) */
    chestLabel: (entity: number, label: string) => call<{ entity: number; label: string }>("chest_label", { entity, label }),
  };
}
export type ProtectAdmin = ReturnType<typeof protectAdmin>;

export function useProtectAdmin(serverId?: ServerId): ProtectAdmin {
  const call = useAdminCaller(serverId);
  return useMemo(() => protectAdmin(call), [call]);
}

function clean<T extends object>(o: T): T {
  return Object.fromEntries(Object.entries(o).filter(([, v]) => v !== null && v !== undefined)) as T;
}

// ---------------------------------------------------------------- checks before sending (texts are the caller's)

export type Problem = { field: string; max?: number } | null;

const STEAM = /^7656119\d{10}$/;
export const isSteamId = (s: string) => STEAM.test(s.trim());

/** Team colors on the wire use six hexadecimal digits. */
export const teamColor = (c: unknown): string | null => typeof c === "string" && /^#[0-9a-f]{6}$/i.test(c) ? c : null;

export function teamProblem(t: TeamInput): Problem {
  const n = t.name.trim();
  // eslint-disable-next-line no-control-regex
  if (n.length < 1 || n.length > LIMITS.nameMax || /[\u0000-\u001f\u007f]/.test(n)) return { field: "name", max: LIMITS.nameMax };
  if (t.color != null && !teamColor(t.color)) return { field: "color" };
  if ((t.members?.length ?? 0) > LIMITS.members) return { field: "members", max: LIMITS.members };
  if (t.members?.some((m) => !isSteamId(m))) return { field: "members" };
  if (t.leaders?.some((l) => !t.members?.includes(l))) return { field: "leaders" };
  return null;
}

export function objectProblem(o: ObjectProtectArgs): Problem {
  if (o.deny && (!o.deny.length || o.deny.some((d) => !(OBJECT_DENY as readonly string[]).includes(d)))) return { field: "deny" };
  if (o.team && o.players?.length) return { field: "owners" };
  if (o.players?.some((p) => !isSteamId(p))) return { field: "players" };
  if (o.slots?.some((s) => !Number.isInteger(s) || s < 0 || s > 1023)) return { field: "slots" };
  if ((o.label?.length ?? 0) > LIMITS.labelMax) return { field: "label", max: LIMITS.labelMax };
  return null;
}

/** "0, 2-4, 7" -> [0, 2, 3, 4, 7]; null for an empty text; undefined when it does not read. */
export function parseSlots(text: string): number[] | null | undefined {
  const s = text.trim();
  if (!s) return null;
  const out = new Set<number>();
  for (const part of s.split(/[\s,]+/).filter(Boolean)) {
    const m = /^(\d+)(?:-(\d+))?$/.exec(part);
    if (!m) return undefined;
    const a = Number(m[1]), b = m[2] != null ? Number(m[2]) : a;
    if (b < a || b > 1023) return undefined;
    for (let i = a; i <= b; i++) out.add(i);
  }
  return [...out].sort((x, y) => x - y);
}

/** [0, 2, 3, 4, 7] -> "0, 2-4, 7" */
export function slotsText(slots: number[] | null | undefined): string {
  if (!slots?.length) return "";
  const parts: string[] = [];
  for (let i = 0; i < slots.length; i++) {
    let j = i;
    while (j + 1 < slots.length && slots[j + 1] === slots[j] + 1) j++;
    parts.push(j > i ? `${slots[i]}-${slots[j]}` : String(slots[i]));
    i = j;
  }
  return parts.join(", ");
}

/** A player's name for a SteamID64: a team's names, then the given lookup, else the id. */
export function nameOf(steamId: string, teams: Team[] | undefined, more?: Map<string, string>): string {
  for (const t of teams ?? []) if (t.names[steamId]) return t.names[steamId];
  return more?.get(steamId) ?? steamId;
}
