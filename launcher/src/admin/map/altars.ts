// The map's Flame Altar layer (0.2.0-dev.31.32, AlphaNovaLight): Kiln.Admin's altars_list (Ops.Altars.cs) as shapes,
// tooltip lines and the Live tab's one line when the layer can't show. Pure: no Leaflet, no React (unit/admin-map-altars.test.ts).
import type { AdminPos } from "../../api/admin";
import { t } from "../../i18n";

/** The first Kiln whose Kiln.Admin lists the Flame Altars. */
export const ALTARS_KILN = "0.2.0-dev.31.32";

/** One altar of altars_list. */
export interface AdminAltar {
  entity: number;
  /** the altar's own id (kept in the save), when Kiln.Blocks reads bases here */
  id?: string;
  /** its base's id: overlapping altar zones are one base */
  base?: string;
  /** the name a player gave the altar */
  name?: string;
  pos: AdminPos;
  center: AdminPos;
  half: AdminPos;
  /** the altar level (1 to 5), when its zone's size tells it */
  level?: number | null;
  abandoned: boolean;
}
export interface AltarsResult {
  altars: AdminAltar[];
  flameLevel?: number | null;
  limit?: number | null;
}

/** What the map draws for one altar. */
export interface AltarShape {
  entity: number;
  /** the altar's own position */
  x: number;
  z: number;
  y: number;
  /** the build zone: its centre and half size (metres) */
  cx: number;
  cz: number;
  hx: number;
  hz: number;
  abandoned: boolean;
  title: string;
  /** under the title: level and zone size */
  sub: string;
  /** the tooltip's last lines (position, base, abandoned) */
  more: string[];
  /** the base's team colour ("#rrggbb"; Kilnwarden's bases_list and teams_list, baseOverlay) */
  color?: string;
  /** the base is protected (bases_list): the box is drawn heavier */
  guarded?: boolean;
}

/** The part of B4's bases_list the overlay reads. */
export interface OverlayBase {
  present: boolean;
  altars: { entity: number | null }[];
  team: string | null;
  protect: { on: boolean };
}
export interface OverlayTeam { id: string; name: string; color: string }

const COLOR = /^#[0-9a-fA-F]{6}$/;

/** The altars with their base's owner team and protection (Kilnwarden only: bases_list and teams_list are lane B4's ops):
 *  the box takes the team's colour, the tooltip says "Team: name" and "Protected". Altars without a base record stay as they are. */
export function baseOverlay(shapes: AltarShape[], bases: readonly OverlayBase[] | null | undefined, teams: readonly OverlayTeam[] | null | undefined): AltarShape[] {
  if (!bases?.length) return shapes;
  return shapes.map((a) => {
    const base = bases.find((b) => b.present && b.altars.some((x) => x.entity === a.entity));
    if (!base) return a;
    const team = base.team ? teams?.find((x) => x.id === base.team) : undefined;
    const more = [...a.more];
    if (team) more.push(t("admin.map.baseTeam", { name: team.name }));
    if (base.protect.on) more.push(t("admin.map.baseProtected"));
    return { ...a, more, color: team && COLOR.test(team.color) ? team.color : a.color, guarded: base.protect.on };
  });
}

const fin = (n: unknown): n is number => typeof n === "number" && Number.isFinite(n);
const okPos = (p: AdminPos | undefined | null): p is AdminPos => !!p && fin(p.x) && fin(p.z);

/** The altars as the map draws them (rows without a usable position are left out). */
export function altarShapes(r: AltarsResult | null | undefined): AltarShape[] {
  const list = (r?.altars ?? []).filter((a) => a && okPos(a.pos ?? a.center));
  const perBase = new Map<string, number>();
  for (const a of list) if (a.base) perBase.set(a.base, (perBase.get(a.base) ?? 0) + 1);
  return list.map((a) => {
    const p = okPos(a.pos) ? a.pos : a.center;
    const c = okPos(a.center) ? a.center : p;
    const hx = fin(a.half?.x) ? Math.abs(a.half.x) : 0, hz = fin(a.half?.z) ? Math.abs(a.half.z) : 0;
    const size = t("admin.map.altarZone", { x: Math.round(hx * 2), z: Math.round(hz * 2) });
    const sub = a.level ? t("admin.map.altarLevelZone", { level: a.level, zone: size }) : size;
    const more = [t("admin.map.posXZH", { x: Math.round(p.x), z: Math.round(p.z), h: Math.round(fin(p.y) ? p.y : 0) })];
    const n = a.base ? perBase.get(a.base) ?? 1 : 1;
    if (n > 1) more.push(t("admin.map.altarBaseOf", { count: n }));
    if (a.abandoned) more.push(t("admin.map.altarAbandoned"));
    return {
      entity: a.entity, x: p.x, z: p.z, y: fin(p.y) ? p.y : 0, cx: c.x, cz: c.z, hx, hz, abandoned: !!a.abandoned,
      title: a.name?.trim() ? a.name.trim() : t("admin.map.altar"), sub, more,
    };
  });
}

/** The Live tab's count line: "3 Flame Altars · Flame level 4 allows 6". */
export function altarsCount(r: AltarsResult | null | undefined): string {
  const n = r?.altars?.length ?? 0;
  return fin(r?.flameLevel) && fin(r?.limit) ? t("admin.map.altarsCountLimit", { count: n, level: r!.flameLevel!, limit: r!.limit! }) : t("admin.map.altarsCount", { count: n });
}

/** Semantic version order of two Kiln versions (0.2.0-dev.31.32): -1, 0, 1, or null when either is not one. A release
 *  is above its pre-releases. */
export function compareKiln(a: string, b: string): -1 | 0 | 1 | null {
  const re = /^v?(\d+)\.(\d+)\.(\d+)(?:-([0-9A-Za-z.-]+))?(?:\+.*)?$/;
  const x = re.exec(a.trim()), y = re.exec(b.trim());
  if (!x || !y) return null;
  const sign = (n: number) => (n < 0 ? -1 : n > 0 ? 1 : 0) as -1 | 0 | 1;
  for (const i of [1, 2, 3]) if (+x[i] !== +y[i]) return sign(+x[i] - +y[i]);
  const p = x[4]?.split(".") ?? [], q = y[4]?.split(".") ?? [];
  if (!p.length || !q.length) return sign(q.length - p.length);
  for (let i = 0; i < Math.min(p.length, q.length); i++) {
    const m = /^\d+$/.test(p[i]), n = /^\d+$/.test(q[i]);
    const c = m && n ? +p[i] - +q[i] : m ? -1 : n ? 1 : p[i] < q[i] ? -1 : p[i] > q[i] ? 1 : 0;
    if (c) return sign(c);
  }
  return sign(p.length - q.length);
}

/** What altarsNote and altarsHidden read: the session's state, whether it lists altars_list, the server's Kiln. */
export interface AltarsState { ready: boolean; hasOp: boolean; kiln?: string | null; error?: string | null }

/** The one line the Live tab shows when the altar layer can't: the server's Kiln is older than ALTARS_KILN (its
 *  Kiln.Admin has no altars_list) or doesn't say which it is, or the last read failed. null: nothing to say (not
 *  connected yet: the tab says that already; or the op isn't open to this user: altarsHidden). */
export function altarsNote(s: AltarsState): string | null {
  if (!s.ready) return null;
  if (!s.hasOp) {
    const older = s.kiln ? compareKiln(s.kiln, ALTARS_KILN) : null;
    if (older === -1) return t("admin.map.altarsNeedKilnRuns", { version: ALTARS_KILN, kiln: s.kiln! });
    if (older === null) return t("admin.map.altarsNeedKiln", { version: ALTARS_KILN });
    return null;
  }
  return s.error ? t("admin.map.altarsError", { message: s.error }) : null;
}

/** True when the Live tab leaves the Flame Altars section out: the server's Kiln has altars_list (ALTARS_KILN or later)
 *  but the session doesn't list it, because the host lists only the ops this user's role may use (Kilnwarden 0.1.8:
 *  where players' bases stand is a moderator read, as build_bases is). No line, no switch: as for a teleport or a new
 *  zone the role may not make. */
export function altarsHidden(s: AltarsState): boolean {
  if (!s.ready || s.hasOp || !s.kiln) return false;
  const c = compareKiln(s.kiln, ALTARS_KILN);
  return c === 0 || c === 1;
}

/** A zone radius dragged on the map: whole metres from the centre to the handle, 1 to 2000 (zones_add's range). */
export function draggedRadius(center: { x: number; z: number }, at: { x: number; z: number }): number {
  const d = Math.hypot(at.x - center.x, at.z - center.z);
  return Math.max(1, Math.min(2000, Math.round(Number.isFinite(d) ? d : 1)));
}
