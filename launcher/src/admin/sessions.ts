// The players' session view (KILNWARDEN ONLY, catalog.ts "playerSessions"): the live player list joined to what the host's
// own log knows (AdminHost.usePlayerActivity: Kilnwarden's activity log), and the players the server has seen but are
// not on now. Pure: unit-tested (unit/admin-sessions.test.ts).
import type { AdminPlayer, AdminPlayerActivity } from "../api/admin";
import type { SeenPlayer } from "./history";

/** One row of the "seen" list. Times are unix seconds (0: unknown), as SeenPlayer's. */
export interface SeenRow {
  /** the SteamID64, or "name:<name>" for a log entry that has none */
  key: string;
  steamId: string | null;
  name: string;
  online: boolean;
  firstSeen: number;
  lastSeen: number;
  /** from the host's log; undefined where the log does not know the player */
  joins?: number;
  playedSeconds?: number;
  playedDays?: number;
  sessionSeconds?: number | null;
}

const secs = (iso: string | null | undefined) => {
  const ms = iso ? Date.parse(iso) : NaN;
  return Number.isFinite(ms) ? Math.floor(ms / 1000) : 0;
};

/** The activity record of a live player: by SteamID64, else by name. */
export function activityOf(p: Pick<AdminPlayer, "steamId" | "name">, activity: readonly AdminPlayerActivity[] | null | undefined): AdminPlayerActivity | undefined {
  if (!activity?.length) return undefined;
  if (p.steamId) {
    const byId = activity.find((a) => a.steamId === p.steamId);
    if (byId) return byId;
  }
  return activity.find((a) => !a.steamId && a.name === p.name);
}

/** Everyone seen: the launcher-style history (SeenPlayer, from the permission file's notes and what was watched) joined by
 *  SteamID64 to the host's log, plus the log's own players the history lacks. Online players (the live list) are marked.
 *  Newest first (online ones first), then by name. */
export function seenRows(known: readonly SeenPlayer[], activity: readonly AdminPlayerActivity[] | null | undefined, online: ReadonlySet<string | undefined>): SeenRow[] {
  const out = new Map<string, SeenRow>();
  for (const k of known)
    out.set(k.steamId, { key: k.steamId, steamId: k.steamId, name: k.name, online: online.has(k.steamId), firstSeen: k.firstSeen, lastSeen: k.lastSeen });
  for (const a of activity ?? []) {
    const key = a.steamId ?? `name:${a.name}`;
    const row = out.get(key) ?? { key, steamId: a.steamId, name: a.name, online: false, firstSeen: 0, lastSeen: 0 };
    row.name = row.name || a.name;
    row.online = row.online || a.online || (!!a.steamId && online.has(a.steamId));
    row.firstSeen = secs(a.firstSeen) || row.firstSeen;
    row.lastSeen = Math.max(row.lastSeen, secs(a.lastSeen));
    row.joins = a.joins;
    row.playedSeconds = a.playedSeconds;
    row.playedDays = a.playedDays;
    row.sessionSeconds = a.sessionSeconds;
    out.set(key, row);
  }
  return [...out.values()].sort((a, b) => Number(b.online) - Number(a.online) || b.lastSeen - a.lastSeen || a.name.localeCompare(b.name));
}

/** A rights text of permissions_get's serverUserGroups ("KickBan, EditBase", "None") as the names players[].rights uses. */
const rightsOf = (text: string): string[] =>
  text.split(",").map((x) => x.trim()).filter((x) => x && x !== "None" && x !== "ReceiveExp").map((x) => x[0].toLowerCase() + x.slice(1)).sort();

/** The name of a player's server user group, as Kiln.Permissions maps it: permissions_get's userGroupIds (an id to a name), else
 *  the only user group of enshrouded_server.json that has exactly the player's rights; null when it cannot tell. */
export function userGroupName(
  player: Pick<AdminPlayer, "userGroupId" | "rights">,
  ids: Record<string, string> | undefined,
  server: { name: string; rights: string }[] | undefined,
): string | null {
  if (player.userGroupId !== undefined && ids?.[String(player.userGroupId)]) return ids[String(player.userGroupId)];
  if (!player.rights || !server?.length) return null;
  const mine = [...player.rights].sort().join(",");
  const same = server.filter((g) => rightsOf(g.rights).join(",") === mine);
  return same.length === 1 ? same[0].name : null;
}
