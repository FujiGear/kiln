// Browser-local preferences shared by the launcher's map and @kiln/admin-ui. No game data or host API needed.
export const READABILITY_KEY = "kiln.admin.map.readability.v1";
export const SIZE_SCALE = { s: 0.8, m: 1, l: 1.3, xl: 1.6 } as const;
export type MapSize = keyof typeof SIZE_SCALE;
export type MapFont = "original" | "sans" | "system";
export interface MapReadability { labelSize: MapSize; iconSize: MapSize; font: MapFont }
export const DEFAULT_READABILITY: Readonly<MapReadability> = { labelSize: "m", iconSize: "m", font: "original" };
type Store = Pick<Storage, "getItem" | "setItem">;
const FONTS: readonly MapFont[] = ["original", "sans", "system"];
const size = (v: unknown): v is MapSize => typeof v === "string" && Object.hasOwn(SIZE_SCALE, v);
const font = (v: unknown): v is MapFont => typeof v === "string" && (FONTS as readonly string[]).includes(v);

/** Each setting is read on its own (as MapView's other stored choices are): a missing or unknown one is its default, the
 *  rest are kept, and fields the record has beyond the three are ignored. Not an object: the original map. */
export function loadReadability(store?: Store): MapReadability {
  try {
    const v: unknown = JSON.parse((store ?? localStorage).getItem(READABILITY_KEY) ?? "null");
    if (v && typeof v === "object" && !Array.isArray(v)) {
      const r = v as Partial<Record<keyof MapReadability, unknown>>;
      return {
        labelSize: size(r.labelSize) ? r.labelSize : DEFAULT_READABILITY.labelSize,
        iconSize: size(r.iconSize) ? r.iconSize : DEFAULT_READABILITY.iconSize,
        font: font(r.font) ? r.font : DEFAULT_READABILITY.font,
      };
    }
  } catch { /* blocked storage or invalid JSON: keep the original map */ }
  return { ...DEFAULT_READABILITY };
}

/** A full/blocked browser store leaves the current in-memory choice usable. */
export function saveReadability(value: MapReadability, store?: Store): void {
  try { (store ?? localStorage).setItem(READABILITY_KEY, JSON.stringify(value)); } catch { /* quota */ }
}

/** ImgMarker uses this for both its canvas drawing and Leaflet's CircleMarker hit-testing bounds. */
export function markerRadius(zoom: number, finderScale: number, size: MapSize): number {
  return Math.max(12, Math.min(40, 6 + zoom * 5)) * finderScale * SIZE_SCALE[size] / 2;
}
