// The Play page's notice when mods did not start (HadToRegister, 2026-12-01: two Greeneye mods needed an update for the
// game build and a Kiln mod threw in OnLoad, and only kiln.log said so). One quiet strip per start, from
// `launch_state.failed` (kiln_manage::start_failures, the files the support report's "failed at the last start" finding
// reads): while that start runs and after it ends, until the player dismisses it or the game starts again. Each mod by its
// display name (its id in the hover) with one plain line for its cause.
import { useSyncExternalStore } from "react";
import type { BootState, StartFailure } from "../api/commands";
import { t } from "../i18n";

/** At most this many mods are named; the rest are counted. */
export const SHOWN = 5;

export interface StartNoticeRow {
  key: string;
  name: string;
  /** The id and where it came from, for the hover ("xhl-vein-mining · Kiln"). */
  title: string;
  line: string;
}

/** The start a notice belongs to: boot.json's pid and write time (Wine reuses pids). */
export function startKey(gameId: string, st: BootState | null | undefined): string | null {
  const b = st?.boot;
  return b ? `${gameId}:${b.pid}:${b.written}` : null;
}

/** The last start's failures to show, or none: no boot.json, nothing failed, a new start on its way (its boot.json is
 *  not there yet: the one there is the run before's), or the player dismissed this start's notice. */
export function noticeFailures(st: BootState | null | undefined, opts: { starting: boolean; running: boolean; dismissed: string | null; key: string | null }): StartFailure[] {
  const failed = st?.failed ?? [];
  if (!st?.boot || !failed.length || !opts.key) return [];
  if (opts.starting || (opts.running && st.stale)) return [];
  if (opts.dismissed === opts.key) return [];
  return failed;
}

/** The plain line for a cause. */
export function causeLine(f: StartFailure): string {
  return f.cause === "update" ? t("play.modStart.update") : f.cause === "declined" ? t("play.modStart.declined") : t("play.modStart.error");
}

/** The rows: the display name (the state file's, else the mod list's, else the id), never a raw id unless there is no name. */
export function noticeRows(failed: StartFailure[], nameOf: (f: StartFailure) => string | null | undefined): StartNoticeRow[] {
  return failed.slice(0, SHOWN).map((f, i) => {
    const name = f.name || nameOf(f) || f.id;
    return { key: `${f.source}:${f.id}:${i}`, name, title: `${f.id} · ${f.sourceName}${f.reason ? `\n${f.reason}` : ""}`, line: causeLine(f) };
  });
}

// ---------------------------------------------------------------- dismissed starts (one per game, kept across restarts)

const KEY = "kiln.modStartNotice.dismissed.";
const listeners = new Set<() => void>();
const memory = new Map<string, string>();

function read(gameId: string): string | null {
  try { return localStorage.getItem(KEY + gameId) ?? memory.get(gameId) ?? null; } catch { return memory.get(gameId) ?? null; }
}

/** Dismisses the notice of one start (the next start's shows again). */
export function dismissStart(gameId: string, key: string) {
  memory.set(gameId, key);
  try { localStorage.setItem(KEY + gameId, key); } catch { /* private mode: this session only */ }
  for (const l of listeners) l();
}

function subscribe(cb: () => void) {
  listeners.add(cb);
  return () => { listeners.delete(cb); };
}

/** The start whose notice the player dismissed for this game. */
export function useDismissedStart(gameId: string): string | null {
  return useSyncExternalStore(subscribe, () => read(gameId), () => null);
}
