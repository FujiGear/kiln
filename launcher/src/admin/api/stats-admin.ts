// Typed calls and live topics of Kiln.Admin's server stats and combat tally (0.2.0-dev.31.33, lane B6): server_stats,
// combat_tally and the "tally" topic. Protocol: docs/kiln/launcher/admin-protocol.md ("Server stats, the combat tally and
// the players' session fields").
//
// KILNWARDEN ONLY (owner 2026-11-29, spec section 7 answer 4): the Kiln Launcher's own host never lists or shows them.
// catalog.ts has the gate (KILNWARDEN_ONLY_OPS, KILNWARDEN_ONLY_TOPICS, useHostOp); a page asks it, then calls these.
import { useEffect, useMemo, useState } from "react";
import { adminTransport, onAdminTopic, useAdminCaller, useAdminServerId, useAdminState, type AdminCall } from "../../api/admin";
import type { ServerId } from "../../api/shared";
import { hostAllowsTopic } from "../catalog";
import type { MetricsPush, ServerStats, TallyRow, TallyTopic } from "../types";

/** The ops of this module (all new in 0.2.0-dev.31.33). */
export const STATS_ADMIN_OPS = ["server_stats", "combat_tally"] as const;
/** The KAP topics of this module. */
export const STATS_ADMIN_TOPICS = ["tally"] as const;
/** The topics useKapTopic follows: this module's, and "metrics" (the overview's live frame and tick times, since 0.2.0-dev.30.9). */
export type StatsAdminTopic = (typeof STATS_ADMIN_TOPICS)[number] | "metrics";

/** Typed calls on a server's session (check `useHostOp(op)` first). */
export function statsOps(call: AdminCall) {
  return {
    serverStats: () => call<ServerStats>("server_stats"),
    /** The rows, most damage dealt first. */
    combatTally: () => call<TallyRow[]>("combat_tally"),
    /** Empties the tally and counts from now; answers the (empty) rows. */
    combatTallyReset: () => call<TallyRow[]>("combat_tally", { reset: true }),
  };
}

/** statsOps on the server's shared session. */
export function useStatsOps(serverId?: ServerId) {
  const call = useAdminCaller(serverId);
  return useMemo(() => statsOps(call), [call]);
}

// one transport subscription per session and topic, shared by every component that listens
const subs = new Map<string, number>();

/** The latest push of a data topic while the component is mounted (null before the first, and where the server or the
 *  host does not offer the topic). Subscribes on the session once however many components listen, and drops the
 *  subscription with the last. */
export function useKapTopic<T>(topic: StatsAdminTopic, serverId?: ServerId): T | null {
  const id = useAdminServerId(serverId);
  const st = useAdminState(id);
  const session = st.status === "ready" ? st.session : null;
  const offered = !!session?.topics.includes(topic) && hostAllowsTopic(topic);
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

/** The "tally" topic. */
export const useTallyTopic = (serverId?: ServerId) => useKapTopic<TallyTopic>("tally", serverId);

/** The "metrics" topic: the newest 2-second window. */
export const useMetricsTopic = (serverId?: ServerId) => useKapTopic<MetricsPush>("metrics", serverId);

// ---------------------------------------------------------------- the tally's columns (pure: unit-tested)

/** Damage dealt to creatures and to players. */
export const dealt = (r: TallyRow) => r.dealtCreatures + r.dealtPlayers;

/** Kills (creatures and players) per death; a player who never died: their kills. */
export const killsPerDeath = (r: TallyRow) => (r.deaths > 0 ? (r.kills + r.playerKills) / r.deaths : r.kills + r.playerKills);

/** The rows' sums. */
export function tallyTotals(rows: readonly TallyRow[]) {
  const sum = (f: (r: TallyRow) => number) => rows.reduce((a, r) => a + f(r), 0);
  return { players: rows.length, dealtCreatures: sum((r) => r.dealtCreatures), dealtPlayers: sum((r) => r.dealtPlayers), taken: sum((r) => r.taken), kills: sum((r) => r.kills), playerKills: sum((r) => r.playerKills), deaths: sum((r) => r.deaths) };
}

/** The tally's rows from the live topic when it has pushed (the newest), else from the op's answer. */
export function tallyRows(topic: TallyTopic | null, fetched: readonly TallyRow[] | undefined): TallyRow[] {
  return [...(topic?.rows ?? fetched ?? [])];
}
