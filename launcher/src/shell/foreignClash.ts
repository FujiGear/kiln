// Two other mods on the same game code (0.2.0-dev.32.12): the Mods page's warning, in words. Backend:
// kiln_manage::foreign_overlap (foreign_clashes). Pure, so the unit tests read the sentences without a launcher.
import type { ClashMod, ClashPlace, ForeignClash, ForeignClashes, ModKind } from "../api/commands";
import type { ModRow } from "./mods";
import { hasKey, t } from "../i18n";

/** A sigdb symbol in a player's words: its area ("ui/NativeTextLine": the game's menu and on-screen text code), the
 *  game function by its name when Kiln has no words for the area, "the same game code" without one. */
export function placeWords(symbol: string | null | undefined): string {
  if (!symbol) return t("shell.foreignClash.placeNone");
  const area = symbol.split("/")[0].toLowerCase();
  const key = `shell.foreignClash.area.${area}`;
  if (symbol.includes("/") && /^[a-z0-9]+$/.test(area) && hasKey(key)) return t("shell.foreignClash.placeArea", { area: t(key), symbol });
  return t("shell.foreignClash.placeSymbol", { symbol });
}

/** One warning: the sentence and the mods the player can switch off from it. */
export interface ClashLine {
  key: string;
  text: string;
  /** The sides in the profile and on, in the pair's order: "Switch <name> off". */
  off: { kind: ModKind; id: string; name: string }[];
}

type Row = Pick<ModRow, "kind" | "id" | "name" | "on" | "entry">;

// A same-id mod in this profile is not necessarily the copy that made the patch.
const rowOf = (m: ClashMod, rows: Row[]) => (m.on != null && m.kind && m.id ? rows.find((r) => r.kind === m.kind && r.id === m.id) ?? null : null);

function sentence(c: ForeignClash, a: string, b: string): string {
  const p: ClashPlace = c.places[0];
  const place = placeWords(p?.symbol);
  if (c.how === "needs") {
    return p?.feature ? t("shell.foreignClash.needs", { a, b, place, feature: p.feature }) : t("shell.foreignClash.needsNoFeature", { a, b, place });
  }
  return c.how === "bytes" ? t("shell.foreignClash.bytes", { a, b, place }) : t("shell.foreignClash.function", { a, b, place });
}

/** The warnings of `report` for the Mods page's rows: each mod named as the list shows it; a pair with a side
 *  switched off since that start is gone (that is the fix), and only the sides the profile has on can be switched
 *  off from here. */
export function clashLines(report: ForeignClashes | null | undefined, rows: Row[]): ClashLine[] {
  const out: ClashLine[] = [];
  for (const c of report?.clashes ?? []) {
    const ra = rowOf(c.a, rows), rb = rowOf(c.b, rows);
    if ((ra && !ra.on) || (rb && !rb.on) || c.a.on === false || c.b.on === false) continue;
    const a = ra?.name || c.a.name, b = rb?.name || c.b.name;
    const off: ClashLine["off"] = [];
    for (const [m, r, name] of [[c.a, ra, a], [c.b, rb, b]] as const) {
      if (r?.on && r.entry && m.kind && m.id) off.push({ kind: m.kind, id: m.id, name });
    }
    out.push({ key: c.key, text: sentence(c, a, b), off });
  }
  return out;
}
