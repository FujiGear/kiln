// Box zones (Kiln.Admin 0.2.0-dev.32.3, AlphaNovaLight): the math behind the box editor on the map and in the Zones
// page's plan view, kept apart from Leaflet and React so it can be tested alone. A box is axis-aligned (no rotation:
// Kiln.Gameplay's ZoneShape.Box has none), around its centre, with the full length of each side (zones_add's
// `size {x, y, z}`, each 1 to 4000 m). On the map x grows to the east and z to the north.
import { t } from "../../i18n";

/** zones_add's side range for a box, in metres (a sphere's radius is 1 to 2000). */
export const SIDE_MIN = 1;
export const SIDE_MAX = 4000;

/** A box's sides: x east-west, y the height, z north-south (full lengths, metres). */
export interface BoxSize { x: number; y: number; z: number }
/** A box seen from above: its centre and its floor's two sides. */
export interface Plan { cx: number; cz: number; sx: number; sz: number }
/** What is dragged: a side (east, west, north, south), a corner, or the whole box. */
export type Grip = "e" | "w" | "n" | "s" | "ne" | "nw" | "se" | "sw" | "move";
export const GRIPS: readonly Exclude<Grip, "move">[] = ["e", "w", "n", "s", "ne", "nw", "se", "sw"];

const clamp = (v: number) => Math.max(SIDE_MIN, Math.min(SIDE_MAX, v));
const tenth = (v: number) => Math.round(v * 10) / 10;

/** A side as the editor keeps it: whole metres (snapped), or tenths with `free` (Alt), always 1 to 4000. */
export function snapSide(v: number, free = false): number {
  if (!Number.isFinite(v)) return SIDE_MIN;
  return clamp(free ? tenth(v) : Math.round(v));
}

/** A box's sides from a sphere's radius when a sphere turns into a box: the box around the sphere (2r each way). */
export function boxFromRadius(radius: number): BoxSize {
  const s = snapSide(2 * (Number.isFinite(radius) && radius > 0 ? radius : 30));
  return { x: s, y: s, z: s };
}

/** A box's corners on the map's floor. */
export function planBox(p: Plan): { min: { x: number; z: number }; max: { x: number; z: number } } {
  return { min: { x: p.cx - p.sx / 2, z: p.cz - p.sz / 2 }, max: { x: p.cx + p.sx / 2, z: p.cz + p.sz / 2 } };
}

/** Where a grip sits on a box (its side's middle, its corner, or the centre for "move"). */
export function gripAt(p: Plan, g: Grip): { x: number; z: number } {
  if (g === "move") return { x: p.cx, z: p.cz };
  const { min, max } = planBox(p);
  return { x: g.includes("e") ? max.x : g.includes("w") ? min.x : p.cx, z: g.includes("n") ? max.z : g.includes("s") ? min.z : p.cz };
}

/**
 * A grip dragged to `at` (map metres). A side moves on its own and the opposite side stays where it is (the centre
 * follows); a corner moves its two sides, the opposite corner stays; `square` (Shift, corners only) makes both floor
 * sides the longer one. Sides snap to whole metres (`free`, Alt: tenths) and never go below 1 m or above 4000 m (a
 * side is never turned inside out: dragged past the other side it stops at 1 m). "move" shifts the whole box by
 * `at - from` (whole metres, or tenths with `free`).
 */
export function dragGrip(start: Plan, grip: Grip, at: { x: number; z: number }, opts: { square?: boolean; free?: boolean; from?: { x: number; z: number } } = {}): Plan {
  const free = !!opts.free;
  if (grip === "move") {
    const from = opts.from ?? { x: start.cx, z: start.cz };
    const step = (v: number) => (free ? tenth(v) : Math.round(v));
    return { ...start, cx: start.cx + step(at.x - from.x), cz: start.cz + step(at.z - from.z) };
  }
  const { min, max } = planBox(start);
  let { sx, sz } = start;
  // the fixed sides: the ones opposite what is dragged
  const ex = grip.includes("e"), wx = grip.includes("w"), nz = grip.includes("n"), sz_ = grip.includes("s");
  if (ex) sx = snapSide(at.x - min.x, free);
  else if (wx) sx = snapSide(max.x - at.x, free);
  if (nz) sz = snapSide(at.z - min.z, free);
  else if (sz_) sz = snapSide(max.z - at.z, free);
  if (opts.square && (ex || wx) && (nz || sz_)) sx = sz = Math.max(sx, sz);
  const cx = ex ? min.x + sx / 2 : wx ? max.x - sx / 2 : start.cx;
  const cz = nz ? min.z + sz / 2 : sz_ ? max.z - sz / 2 : start.cz;
  return { cx, cz, sx, sz };
}

/** The height slider runs on a log scale (1 m to 4000 m over 0..1000), so low walls and whole mountains both fit. */
export const HEIGHT_STEPS = 1000;
const LOG_MAX = Math.log(SIDE_MAX);
/** A height as the slider shows it: 0 at 1 m, 1000 at 4000 m. */
export function heightToSlider(h: number): number {
  return Math.round((Math.log(clamp(Number.isFinite(h) ? h : SIDE_MIN)) / LOG_MAX) * HEIGHT_STEPS);
}
/** The height at a slider position, rounded to a step that suits its size (1 m up to 50 m, then 5, 10 and 50 m). */
export function sliderToHeight(p: number): number {
  const v = Math.exp((Math.max(0, Math.min(HEIGHT_STEPS, p)) / HEIGHT_STEPS) * LOG_MAX);
  const step = v < 50 ? 1 : v < 200 ? 5 : v < 1000 ? 10 : 50;
  return clamp(Math.round(v / step) * step);
}

/** The height presets beside the slider. A box stands around its centre, so "ground to sky" is the tallest box there
 *  is (4000 m: 2000 m above and below a centre on the ground). */
export const HEIGHT_PRESETS = [
  { key: "low", h: 10 },
  { key: "house", h: 30 },
  { key: "tower", h: 100 },
  { key: "sky", h: SIDE_MAX },
] as const;

const num = (v: number) => (Number.isInteger(v) ? String(v) : v.toFixed(1));
/** "24 × 40 m, 30 m high" (east-west × north-south, then the height). */
export function boxText(s: BoxSize): string {
  return t("admin.zones.shape.boxSize", { x: num(s.x), z: num(s.z), y: num(s.y) });
}
/** "24 × 40 × 30 m": the table's short form. */
export function boxShort(s: BoxSize): string {
  return t("admin.zones.shape.boxShort", { x: num(s.x), z: num(s.z), y: num(s.y) });
}
/** The ground a box covers, in square metres (whole). */
export const boxArea = (s: Pick<BoxSize, "x" | "z">) => Math.round(s.x * s.z);

/** A size as zones_list gives it is usable: three sides of 1 to 4000 m. */
export function okSize(s: unknown): s is BoxSize {
  const o = s as BoxSize | null | undefined;
  return !!o && [o.x, o.y, o.z].every((v) => typeof v === "number" && Number.isFinite(v) && v >= SIDE_MIN && v <= SIDE_MAX);
}

/** The plan view's scale (pixels per metre) for a box in a `w` x `h` frame: the box takes most of it, whatever its size. */
export function planScale(sx: number, sz: number, w: number, h: number, fill = 0.62): number {
  return Math.min((w * fill) / Math.max(sx, SIDE_MIN), (h * fill) / Math.max(sz, SIDE_MIN));
}
