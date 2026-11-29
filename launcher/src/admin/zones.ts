// Protection zones, shared by the Zones page and the map. The op is Kiln.Admin's zones_add (kiln.gameplay; kept in kiln/data/kiln-admin/zones.json).
import { create } from "zustand";
import type { AdminPos } from "../api/admin";
import type { Json } from "../api/shared";
import { t } from "../i18n";
import { steamIdError } from "./common";

export const ACTIONS = ["build", "break", "terraform", "interact", "loot", "craft", "spawn"] as const;
/** Since 0.2.0-dev.31.33 (Kilnwarden only, lane B4): item moves into and out of containers, and Flame Altar actions. */
export const MORE_ACTIONS = ["transfer", "altar"] as const;
export const DEFAULT_DENY = ["build", "break", "terraform", "interact", "loot"];
/** What a zone action is called (unknown actions show as they are). */
export function actionLabel(a: string): string {
  switch (a) {
    case "build": return t("admin.zones.action.build");
    case "break": return t("admin.zones.action.break");
    case "terraform": return t("admin.zones.action.terraform");
    case "interact": return t("admin.zones.action.interact");
    case "loot": return t("admin.zones.action.loot");
    case "craft": return t("admin.zones.action.craft");
    case "spawn": return t("admin.zones.action.spawn");
    case "transfer": return t("admin.zones.action.transfer");
    case "altar": return t("admin.zones.action.altar");
    default: return a;
  }
}
/** What a zone action covers (tooltip). */
export function actionHint(a: string): string | undefined {
  switch (a) {
    case "build": return t("admin.zones.actionHint.build");
    case "break": return t("admin.zones.actionHint.break");
    case "terraform": return t("admin.zones.actionHint.terraform");
    case "interact": return t("admin.zones.actionHint.interact");
    case "loot": return t("admin.zones.actionHint.loot");
    case "craft": return t("admin.zones.actionHint.craft");
    case "spawn": return t("admin.zones.actionHint.spawn");
    case "transfer": return t("admin.zones.actionHint.transfer");
    case "altar": return t("admin.zones.actionHint.altar");
    default: return undefined;
  }
}

export interface ZoneForm {
  name: string;
  x: string;
  y: string;
  z: string;
  radius: string;
  deny: string[];
  owners: string[];
  allowAdmins: boolean;
  editing: boolean;
  /** Kilnwarden only (lane B4): the hosts the interact/loot/transfer denies cover (null: all) */
  kinds?: string[] | null;
  /** Kilnwarden only (lane B4): a safe zone (no PvP) or an arena */
  pvp?: "safe" | "arena" | null;
  /** Kilnwarden only (lane B4): an altar id; the zone follows that base's box */
  base?: string | null;
}
export const blankZone = (): ZoneForm => ({ name: "", x: "", y: "", z: "", radius: "30", deny: [...DEFAULT_DENY], owners: [], allowAdmins: true, editing: false });

/** zones_add args, or the first problem. `extended`: Kilnwarden's fields (lane B4: transfer and altar, kinds, safe and
 *  arena zones, base zones); the launcher's Zones page never sends them. */
export function zoneArgs(f: ZoneForm, extended = false): { args?: Record<string, Json>; error?: string } {
  const name = f.name.trim();
  if (!name || name.length > 64) return { error: t("admin.zones.nameRange") };
  const actions: readonly string[] = extended ? [...ACTIONS, ...MORE_ACTIONS] : ACTIONS;
  const base = extended && f.base ? f.base : null;
  const pvp = extended && f.pvp ? f.pvp : null;
  let where: Record<string, Json> = {};
  if (!base) {
    const num = (s: string) => (s.trim() === "" ? NaN : Number(s));
    const pos = { x: num(f.x), y: num(f.y), z: num(f.z) };
    if (![pos.x, pos.y, pos.z].every(Number.isFinite)) return { error: t("admin.zones.needCentre") };
    if (![pos.x, pos.y, pos.z].every((v) => v >= -1e6 && v <= 1e6)) return { error: t("admin.zones.centreRange") };
    const radius = num(f.radius);
    if (!Number.isFinite(radius) || radius < 1 || radius > 2000) return { error: t("admin.zones.radiusRange") };
    where = { x: pos.x, y: pos.y, z: pos.z, radius };
  }
  if ((!f.deny.length && !pvp) || f.deny.some((a) => !actions.includes(a))) return { error: t("admin.zones.pickDeny", { actions: actions.join(", ") }) };
  if (f.owners.length > 64) return { error: t("admin.zones.ownersMax") };
  for (const o of f.owners) {
    const e = steamIdError(o, true);
    if (e) return { error: e };
  }
  const deny = [...new Set(f.deny)].sort((a, b) => actions.indexOf(a) - actions.indexOf(b));
  const extra: Record<string, Json> = {};
  if (extended) {
    // always sent, null to clear: on a zone that is there already, Kiln.Admin keeps a key the request leaves out (so the
    // launcher's page and the map's radius edit, which never send these, keep them)
    extra.kinds = f.kinds?.length ? [...new Set(f.kinds)] : null;
    extra.pvp = pvp;
    extra.base = base;
  }
  return { args: { name, ...where, deny, owners: [...new Set(f.owners)].sort(), allowAdmins: f.allowAdmins, ...extra } };
}

/** A centre picked on the map for the Zones form ("Protect an area here…"). */
export const useZoneDraft = create<{ draft: AdminPos | null; set: (p: AdminPos | null) => void }>((set) => ({ draft: null, set: (draft) => set({ draft }) }));

/** The map focuses here when it opens (other pages: "Show on map"). */
export const useMapFocus = create<{ focus: { x: number; z: number; zoom?: number } | null; set: (f: { x: number; z: number; zoom?: number } | null) => void }>((set) => ({ focus: null, set: (focus) => set({ focus }) }));
