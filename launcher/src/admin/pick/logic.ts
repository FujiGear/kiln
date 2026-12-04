// The admin pickers' pure parts: what a picker lists (PickOption), how typing narrows it, the list's keys, what counts
// as a pasted raw id, and the steppers' arithmetic. No React, no hub: unit/admin-pick-logic.test.ts runs it as it is.
// The pieces on top: ./EntityPicker.tsx (the combobox), ./controls.tsx (steppers, choices, chips, swatches).

/** A short fact after an entry's name: its kind, its level, "boss", its category. */
export interface PickTag {
  label: string;
  /** a k-tone-* word (ok, warn, err, info, idle, ember, gold) */
  tone?: string;
  title?: string;
}

/** One entry of a picker's list. */
export interface PickOption<T = unknown> {
  /** what is stored and sent: a template name, a GUID, an item id as text, a SteamID64 */
  id: string;
  /** what players see */
  name: string;
  /** a small second text that is a fact, not an id (a permission node's description, a team's member count); none
   *  by default */
  sub?: string;
  /** what it is inside the game (a debug name and number, a template name, a SteamID64): never drawn as text (owner
   *  2026-11-29), only the row's and the box's hover title and their screen-reader description, and a search key.
   *  Default: the id where it is not the name; "" for none. */
  ref?: string;
  tags?: PickTag[];
  /** entries of one group are listed together under this heading */
  group?: string;
  /** more words to find it by (never shown): a GUID, a faction, a debug name */
  keywords?: string;
  /** a class for the name (a rarity's colour: ka-rarity-rare) */
  tone?: string;
  /** what its picture is looked up by (an item's debug name); none: the neutral tile */
  icon?: string | null;
  /** the name is only a guess made from a debug name (./names.tsx): drawn as one */
  guess?: boolean;
  /** what it also goes by, exactly (never shown as its name): its debug name, its registry id. Typed or pasted whole,
   *  one of these is this entry, not a raw id beside it. */
  aliases?: readonly string[];
  /** the row it was made from */
  data?: T;
}

/** Lower case, without accents: "Élan" is found by "elan". */
export function fold(text: string): string {
  return text.normalize("NFD").replace(/[̀-ͯ]/g, "").toLowerCase();
}

const words = (text: string) => text.split(/[^\p{L}\p{N}]+/u).filter(Boolean);

/** 0: the name starts with what was typed; 1: a word of the name starts with its first word; 2: the id or a keyword
 *  does; 3: the name has it; 4: it is somewhere else; -1: no match. Every typed word must be in the name, the id or
 *  the small text or what it is in the game (`ref`); the keywords (a GUID, a faction) count only from three letters on, so that one letter does not
 *  find every entry whose GUID happens to hold it. */
function score(o: PickOption, query: string, parts: string[]): number {
  const name = fold(o.name);
  const id = fold(o.id);
  const shown = `${name} ${id} ${fold(o.sub ?? "")} ${fold(o.ref ?? "")}`;
  const keys = fold(o.keywords ?? "");
  if (!parts.every((p) => shown.includes(p) || (p.length >= 3 && keys.includes(p)))) return -1;
  if (name.startsWith(query)) return 0;
  if (words(name).some((w) => w.startsWith(parts[0]))) return 1;
  if (id.startsWith(query) || words(`${id} ${keys} ${fold(o.sub ?? "")} ${fold(o.ref ?? "")}`).some((w) => w.startsWith(parts[0]))) return 2;
  if (name.includes(parts[0])) return 3;
  return 4;
}

/** What an option is inside the game, for its hover title and screen-reader description: its `ref`, else its id
 *  where that is not its name; null for none. Never drawn as text. */
export function optionRef(o: Pick<PickOption, "id" | "name" | "ref">): string | null {
  const r = (o.ref ?? (o.id !== o.name ? o.id : "")).trim();
  return r && r !== o.name ? r : null;
}

/** The options that match `query`, best first; all of them in their own order for an empty query. */
export function rankOptions<O extends PickOption>(options: readonly O[], query: string): O[] {
  const q = fold(query).trim().replace(/\s+/g, " ");
  if (!q) return [...options];
  const parts = q.split(" ");
  return options
    .map((o, i) => ({ o, i, s: score(o, q, parts) }))
    .filter((x) => x.s >= 0)
    .sort((a, b) => a.s - b.s || a.i - b.i)
    .map((x) => x.o);
}

/** The ranked options in groups, each group where its first option stands (ungrouped ones as ""). At most `limit`
 *  options are kept; `more` says how many were left out. */
export function groupOptions<O extends PickOption>(ranked: readonly O[], limit = 80): { groups: { name: string; options: O[] }[]; more: number } {
  const shown = ranked.slice(0, limit);
  const groups: { name: string; options: O[] }[] = [];
  for (const o of shown) {
    const name = o.group ?? "";
    let g = groups.find((x) => x.name === name);
    if (!g) groups.push((g = { name, options: [] }));
    g.options.push(o);
  }
  return { groups, more: ranked.length - shown.length };
}

/** The option a stored id belongs to (ids compare without case: GUIDs and hex ids are written both ways); null: none. */
export function optionFor<O extends PickOption>(options: readonly O[], id: string | null | undefined): O | null {
  const want = (id ?? "").trim().toLowerCase();
  if (!want) return null;
  return options.find((o) => o.id.toLowerCase() === want) ?? null;
}

/** Exact ids take precedence, then names, then what an entry also goes by (its debug name). A name or an alias that
 *  several entries share needs an explicit choice from the list. */
export function exactPick<O extends PickOption>(options: readonly O[], text: string): O | "ambiguous" | null {
  const id = optionFor(options, text);
  if (id) return id;
  const name = fold(text);
  const matches = options.filter((o) => fold(o.name) === name);
  if (matches.length) return matches.length > 1 ? "ambiguous" : matches[0];
  const want = text.trim().toLowerCase();
  const also = want ? options.filter((o) => o.aliases?.some((a) => a.toLowerCase() === want)) : [];
  return also.length > 1 ? "ambiguous" : also[0] ?? null;
}

/** True when the text is exactly an entry of the list (its id, its name, or what it also goes by): nothing to offer
 *  "as typed" beside it. */
export function isExact(options: readonly PickOption[], text: string): boolean {
  return exactPick(options, text) !== null;
}

// ---------------------------------------------------------------- the list's keys (the ARIA combobox pattern)

export interface ListState {
  open: boolean;
  /** the highlighted row; -1: none */
  at: number;
}

/** What a key does besides moving the highlight: "pick" the highlighted row, take the text as "typed" (a raw id), or
 *  "revert" the text to the stored entry's name. */
export type KeyAction = "none" | "pick" | "typed" | "revert";

/** One key in the picker's text box. `count`: the rows listed. `handled`: the key is the picker's (the caller stops it
 *  there); Esc with the list closed and Tab are not, so a dialog still closes and the focus still moves on. */
export function keyStep(s: ListState, key: string, count: number): { state: ListState; action: KeyAction; handled: boolean } {
  const closed: ListState = { open: false, at: -1 };
  switch (key) {
    case "ArrowDown":
      return { state: { open: true, at: count ? (s.open ? (s.at + 1) % count : 0) : -1 }, action: "none", handled: true };
    case "ArrowUp":
      return { state: { open: true, at: count ? (s.open && s.at > 0 ? s.at - 1 : count - 1) : -1 }, action: "none", handled: true };
    case "Home":
    case "End":
      if (!s.open || !count) return { state: s, action: "none", handled: false };
      return { state: { open: true, at: key === "Home" ? 0 : count - 1 }, action: "none", handled: true };
    case "Enter":
      return { state: closed, action: s.open && s.at >= 0 && s.at < count ? "pick" : "typed", handled: true };
    case "Escape":
      return s.open ? { state: closed, action: "revert", handled: true } : { state: s, action: "none", handled: false };
    case "Tab":
      return { state: closed, action: "none", handled: false };
    default:
      return { state: s, action: "none", handled: false };
  }
}

// ---------------------------------------------------------------- where the open list goes

export interface Box {
  left: number;
  top: number;
  right: number;
  bottom: number;
}

/** Where the open list stands in the window (px, for `position: fixed`): under its box and at least `LIST_MIN_WIDTH`
 *  wide, so a picker in a narrow column (a 300 px aside) still shows whole rows; moved left where it would leave the
 *  window; above the box where there is little room below and more above; never taller than what fits. `top` is set
 *  for a list below its box, `bottom` (from the window's foot) for one above it. On a phone-width window it is a
 *  sheet: the window's whole width, from under the box to the window's foot. */
export interface ListPlace {
  sheet: boolean;
  above: boolean;
  left: number;
  width: number;
  top?: number;
  bottom?: number;
  maxHeight: number;
}

export const LIST_MIN_WIDTH = 360;
export const LIST_MAX_HEIGHT = 360;
/** A window this wide or narrower shows the list as a sheet. */
export const SHEET_BELOW = 640;

export function placeList(box: Box, view: { width: number; height: number }): ListPlace {
  const sheet = view.width <= SHEET_BELOW;
  const margin = 8;
  const gap = sheet ? 6 : 4;
  const width = sheet ? view.width : Math.min(Math.max(box.right - box.left, LIST_MIN_WIDTH), view.width - 2 * margin);
  const left = sheet ? 0 : Math.max(margin, Math.min(box.left, view.width - margin - width));
  const below = view.height - box.bottom - gap - (sheet ? 0 : margin);
  const over = box.top - gap - margin;
  const above = below < Math.min(220, LIST_MAX_HEIGHT) && over > below;
  const room = Math.max(96, above ? over : below);
  const maxHeight = sheet ? room : Math.min(LIST_MAX_HEIGHT, room);
  return above
    ? { sheet, above, left, width, bottom: view.height - box.top + gap, maxHeight }
    : { sheet, above, left, width, top: box.bottom + gap, maxHeight };
}

/** True while a box can be seen: it overlaps every one of `clips` (the window and each box around it that scrolls or
 *  cuts off what overflows it). A list whose box was scrolled away is not drawn: drawn on the body, it would float over
 *  the page's head or foot with no box to belong to. */
export function inView(box: Box, clips: readonly Box[]): boolean {
  return clips.every((c) => box.right > c.left && box.left < c.right && box.bottom > c.top && box.top < c.bottom);
}

/** A node as far as listHost walks it (a DOM node; a plain object in the tests). */
export interface HostNode {
  parentNode: HostNode | null;
  getAttribute?: (name: string) => string | null;
}

/** Where a picker's open list is drawn: in the modal dialog the picker is in (its element with aria-modal="true"),
 *  else (null) on the page's body. While an aria-modal dialog is open, screen readers leave out everything outside it,
 *  so a list on the body would be out of their reach (the options aria-activedescendant names); inside the dialog it
 *  is still `position: fixed` (a dialog has no transform once it has opened), above the dialog's own content. */
export function listHost<N extends HostNode>(from: N | null): N | null {
  for (let n: HostNode | null = from; n; n = n.parentNode)
    if (typeof n.getAttribute === "function" && n.getAttribute("aria-modal") === "true") return n as N;
  return null;
}

// ---------------------------------------------------------------- raw ids

const GUID = /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i;

/** True when a text reads as an id somebody pasted (a GUID, a number, a hex id, a debug name with `_`, a Kiln id with
 *  `:`, a dotted node), not as a name somebody is half way through typing. */
export function looksLikeId(text: string): boolean {
  const s = text.trim();
  if (s.length < 3 || /\s/.test(s)) return false;
  if (GUID.test(s) || /^#?\d{3,}$/.test(s) || /^0x[0-9a-f]+$/i.test(s)) return true;
  if (/[_:]/.test(s)) return true;
  return /^[a-z0-9_:-]+(\.[a-z0-9_:*-]+)+$/.test(s);
}

/** What leaving the text box does with its text: "pick" the entry whose name or id it is exactly, keep a pasted "raw"
 *  id as typed, "clear" the choice when the box was emptied, or "revert" (nothing changes: the text is the stored
 *  entry's own, a half-typed name, or a name several entries share). */
export function pickOnBlur<O extends PickOption>(options: readonly O[], text: string, value: string):
  { kind: "pick"; option: O } | { kind: "raw"; id: string } | { kind: "clear" } | { kind: "revert" } {
  const s = text.trim();
  if (!s) return value ? { kind: "clear" } : { kind: "revert" };
  const same = (o: O) => o.id.toLowerCase() === value.trim().toLowerCase();
  const match = exactPick(options, s);
  if (match === "ambiguous") return { kind: "revert" };
  if (match) return same(match) ? { kind: "revert" } : { kind: "pick", option: match };
  if (looksLikeId(s)) return s === value ? { kind: "revert" } : { kind: "raw", id: s };
  return { kind: "revert" };
}

// ---------------------------------------------------------------- steppers

export interface StepRule {
  min?: number;
  max?: number;
  /** the value must be more than this (a factor above 0): a step never lands on it or below, the box refuses it */
  above?: number;
  /** default 1 */
  step?: number;
  integer?: boolean;
  /** where a step from "nothing set" lands; default the lower end, else 0 */
  start?: number;
}

const decimals = (n: number) => { const s = String(n); const i = s.indexOf("."); return s.includes("e") ? 6 : i < 0 ? 0 : s.length - i - 1; };

/** A stepper's value after one press of its minus (-1) or plus (1) button: one step on the grid of the step's
 *  multiples (300 s by 30 goes to 330 even where the range starts at 10), inside the range (a step past an end stops
 *  at it), without float dust. A value between two steps goes to the next one that way. A step that would land on
 *  `above` or below it leaves the value as it is. */
export function stepValue(value: number | null | undefined, dir: -1 | 1, r: StepRule): number {
  const clamp = (v: number) => Math.min(r.max ?? Infinity, Math.max(r.min ?? -Infinity, v));
  const step = r.step && r.step > 0 ? r.step : 1;
  if (value === null || value === undefined || !Number.isFinite(value)) return clamp(r.start ?? r.min ?? (r.above !== undefined ? r.above + step : 0));
  const k = value / step;
  const near = Math.round(k);
  const onGrid = Math.abs(k - near) < 1e-6;
  const next = (onGrid ? near + dir : dir > 0 ? Math.ceil(k) : Math.floor(k)) * step;
  const places = Math.max(decimals(step), decimals(r.min ?? 0));
  const rounded = r.integer ? Math.round(next) : Number(next.toFixed(places));
  const v = clamp(rounded);
  return r.above !== undefined && v <= r.above ? value : v;
}

// ---------------------------------------------------------------- values applied as they are changed

/** How long a value applied to the server as it is changed (a Content or Game data field) waits for the next change. */
export const SETTLE_MS = 450;

/** A value that goes to the server as an admin changes it (Content, Game data: no Set button), but not one call per
 *  click: a change is sent once the changes stop for `ms` (ten presses of a stepper's plus are one call, with the last
 *  value; there and back again is none), or at once with `flush` (the focus left the control, the page goes). One call
 *  at a time: a change made while one is on its way goes after it, and only the newest. `idle` runs when nothing waits
 *  or is on its way any more (the control then shows the server's value again). */
export class Settle<V> {
  private want: { v: V; before: V; followsWrite: boolean } | null = null;
  private busy = false;
  private timer: ReturnType<typeof setTimeout> | null = null;

  constructor(private readonly o: { ms: number; send: (v: V) => Promise<unknown>; current: () => V; same: (a: V, b: V) => boolean; idle?: () => void }) {}

  change(v: V): void {
    if (this.want) this.want.v = v;
    else this.want = { v, before: this.o.current(), followsWrite: this.busy };
    if (this.timer) clearTimeout(this.timer);
    this.timer = setTimeout(() => { this.timer = null; this.go(); }, this.o.ms);
  }

  flush(): void {
    if (this.timer) { clearTimeout(this.timer); this.timer = null; }
    this.go();
  }

  private go(): void {
    if (this.busy || !this.want) return;
    const { v, before, followsWrite } = this.want;
    this.want = null;
    // A refetch can still show the value from before an in-flight write. A queued reversal must reach the server.
    if (!followsWrite && this.o.same(v, before)) { this.o.idle?.(); return; }
    this.busy = true;
    this.o.send(v).catch(() => undefined).finally(() => {
      this.busy = false;
      if (this.want && !this.timer) this.go();
      else if (!this.want) this.o.idle?.();
    });
  }
}
