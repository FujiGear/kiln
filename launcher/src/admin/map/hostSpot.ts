// A host's own entries in the map's menu for a spot (AdminHost.mapSpotItems, since 0.2.0-dev.32.17: Kilnwarden's "Place a
// Flame Altar here…"). MapView asks for them when the "This spot" menu opens and again when the ground's height there
// comes in, and puts them after its own entries for the spot. Nothing here is React: unit/admin-map-host-items.test.ts.
import type { AdminHost, AdminMapSpot } from "../../api/admin";
import type { ReactNode } from "react";
import type { Spot } from "./engine";

/** A spot as a host is given it: x and z as the map has them (to a tenth of a metre), the ground's height where it is
 *  known (a finite number), else no `ground`. */
export function mapSpotOf(pos: Spot): AdminMapSpot {
  return typeof pos.y === "number" && Number.isFinite(pos.y) ? { x: pos.x, z: pos.z, ground: pos.y } : { x: pos.x, z: pos.z };
}

/** One host entry as the menu draws it: `run` is called once the menu has closed. */
export interface HostSpotEntry {
  id: string;
  label: string;
  icon?: ReactNode;
  run: () => void;
}

/** The host's entries for a spot. No function, one that throws or answers something other than a list: none (logged).
 *  An entry without a label or an onSelect is left out; `run` calls onSelect with the spot, and logs what it throws or
 *  a promise it returns that rejects (the host's own errors are its to show). */
export function hostSpotEntries(give: AdminHost["mapSpotItems"], pos: Spot, log: (msg: string, e: unknown) => void = defaultLog): HostSpotEntry[] {
  if (!give) return [];
  const spot = mapSpotOf(pos);
  let items: unknown;
  try {
    items = give({ ...spot });
  } catch (e) {
    log("mapSpotItems threw", e);
    return [];
  }
  if (!Array.isArray(items)) return [];
  const out: HostSpotEntry[] = [];
  for (const [i, it] of items.entries()) {
    if (!it || typeof it.label !== "string" || !it.label || typeof it.onSelect !== "function") continue;
    const id = typeof it.id === "string" && it.id ? it.id : `host-${i}`;
    out.push({
      id, label: it.label, icon: it.icon,
      run: () => {
        try {
          const r: unknown = it.onSelect({ ...spot });
          if (r && typeof (r as Promise<unknown>).then === "function") (r as Promise<unknown>).then(undefined, (e: unknown) => log(`map entry ${id} failed`, e));
        } catch (e) {
          log(`map entry ${id} failed`, e);
        }
      },
    });
  }
  return out;
}

function defaultLog(msg: string, e: unknown) {
  console.error(`[admin map] ${msg}`, e);
}
