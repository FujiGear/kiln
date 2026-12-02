// The main list's More button while bar links are in its menu (HadToRegister 12-02): its name and tooltip say which
// ("More: Engines, Catalog") and a small ember dot sits on it. A link that leaves the bar or comes back flies: the
// genie (./barGenie.ts), drawn on a canvas under the links' row (MainList renders it in the bar; BarGenie lays it over
// the actions group each frame, so nothing is drawn over the filter row or the page). On arrival the button nudges and
// glows once, then keeps its dot. Under prefers-reduced-motion: the dot and the name, nothing flies (turned on
// mid-flight, every flight ends at once, and nothing plays again when motion comes back). The dot is drawn over the
// button (absolute) and the nudge is a transform, so the bar's fit (MainList useBarFit) measures the same 32 px.
import { useEffect, useLayoutEffect, useRef, type RefObject } from "react";
import { currentLocale, type TFunction } from "../../i18n";
import { GenieEngine, GenieWatch, GLIDE, STAGGER_MS, withAlpha, type Box, type GenieHost, type Moves, type Palette, type Sprite } from "./barGenie";

/** The More button's name (its tooltip and its menu's name too): the plain one with every link on the bar, else
 *  "More: …" naming the links in the menu, in the bar's order. */
export function moreLabel(t: TFunction, inMenu: readonly string[]): string {
  if (!inMenu.length) return t("mods.list.moreActions");
  return t("mods.list.moreLinks", { links: new Intl.ListFormat(currentLocale(), { style: "short", type: "unit" }).format(inMenu) });
}

/** The ember dot on the More button, while bar links are in its menu. */
export function MoreDot({ inMenu }: { inMenu: number }) {
  return inMenu > 0 ? <span className="k-more-dot" aria-hidden="true" /> : null;
}

const MOTION = "(prefers-reduced-motion: reduce)";
const reducedMotion = () => typeof window !== "undefined" && !!window.matchMedia?.(MOTION).matches;
/** The canvas reaches this far above and below the links' row (the filter row is 6 px above it when the bar wraps). */
const REACH = 3;
/** Room around a link's text in its pictures (the ember glow of its letters). */
const PAD = 6;
/** The arrival's glow starts this long after the nudge. */
const GLOW_DELAY = 260;

export interface GenieRefs {
  bar: RefObject<HTMLDivElement | null>;
  /** The actions group: the links (data-link) and the More button (.k-mods-more). */
  acts: RefObject<HTMLDivElement | null>;
  /** The hidden copies of every link (data-link), for their text and font. */
  measure: RefObject<HTMLDivElement | null>;
  fx: RefObject<HTMLCanvasElement | null>;
}

const boxOf = (r: DOMRect): Box => ({ left: r.left, top: r.top, width: r.width, height: r.height });

/** The genie on one bar: what flies when (GenieWatch), the flights (GenieEngine), and the page side of both. Places are
 *  kept relative to the actions row, as last seen (a link that leaves is drawn from where it was), and turned into page
 *  coordinates when drawn, so a list that scrolls or a bar that moves takes them along. */
export class BarGenie implements GenieHost {
  readonly watch = new GenieWatch();
  readonly engine = new GenieEngine(this);
  private places = new Map<string, Box>();
  private baselines = new Map<string, number>();
  private glides = new Map<string, Animation>();
  private nudge: Animation | null = null;
  private glow: Animation | null = null;
  private settle = 0;
  /** When the next link into the menu may set off: links leaving in one jump go one after another, also when the bar
   *  fits itself over several commits (one link a commit). */
  private nextInto = 0;
  /** The canvas's place and size as last written ("": hidden). */
  private fxAt = "";
  /** The More button's place as last seen, from the actions row's right end and top (as `places`): the last link back
   *  empties a menu that held only links, and its ember sets off from where the button was. */
  private moreAt: Box | null = null;

  constructor(private refs: GenieRefs) {}

  private linkEl(id: string) {
    return this.refs.acts.current?.querySelector<HTMLElement>(`[data-link="${id}"]`) ?? null;
  }
  private moreEl() {
    return this.refs.acts.current?.querySelector<HTMLElement>(".k-mods-more") ?? null;
  }

  /** A commit of the bar: flies what changed (when it is news), then notes where everything is. */
  commit(links: readonly string[], inline: readonly string[]): void {
    const moves = this.watch.commit({ links, inline }, reducedMotion());
    if (this.watch.waiting && !this.settle) this.settle = requestAnimationFrame(() => { this.settle = 0; this.watch.painted(); });
    if (moves.into.length || moves.out.length) this.play(moves, inline);
    this.record();
  }

  /** Notes each bar link's place as seen now (a gliding link where it is drawn), from the actions row's right end and
   *  top: the row is right-aligned, so a place kept from a wider window (the bar fits itself before a resized frame is
   *  painted, before this sees it) is where the link would be now, had it stayed. */
  record(): void {
    const acts = this.refs.acts.current;
    if (!acts) return;
    const a = acts.getBoundingClientRect();
    for (const el of acts.querySelectorAll<HTMLElement>("[data-link]")) {
      const id = el.dataset.link!, r = el.getBoundingClientRect();
      this.places.set(id, { left: r.left - a.right, top: r.top - a.top, width: r.width, height: r.height });
      if (!this.baselines.has(id)) this.baselines.set(id, baselineIn(el));
    }
    const more = this.moreEl()?.getBoundingClientRect();
    if (more) this.moreAt = { left: more.left - a.right, top: more.top - a.top, width: more.width, height: more.height };
  }

  private placed(id: string): (() => Box | null) | null {
    const rel = this.places.get(id);
    if (!rel) return null;
    return () => {
      const a = this.refs.acts.current?.getBoundingClientRect();
      return a ? { ...rel, left: a.right + rel.left, top: a.top + rel.top } : null;
    };
  }

  private play(moves: Moves, inline: readonly string[]): void {
    // the links that stay wait, then glide from where they were seen
    const stay: { id: string; el: HTMLElement; was: Box }[] = [];
    for (const id of inline) {
      const el = this.linkEl(id), was = this.placed(id)?.();
      if (!el || !was || moves.out.includes(id)) continue;
      this.glides.get(id)?.cancel();
      stay.push({ id, el, was });
    }
    const row = this.refs.acts.current?.getBoundingClientRect();
    const shift = row ? intoRow(stay.map((s) => s.was), row) : 0;
    for (const { id, el, was } of stay) {
      const dx = was.left + shift - el.getBoundingClientRect().left;
      if (Math.abs(dx) < 0.5) continue;
      // seen past the row's ends (the window jumped narrower and the bar showed one frame before fitting itself): they
      // start inside the row and go at once, so no label is held cut off
      const a = el.animate([{ transform: `translateX(${dx}px)` }, { transform: "none" }], { ...GLIDE, delay: shift ? 0 : GLIDE.delay, fill: "backwards" });
      this.glides.set(id, a);
      a.onfinish = () => { if (this.glides.get(id) === a) this.glides.delete(id); };
    }
    let flew = false;
    for (const id of moves.into) {
      const from = this.placed(id);
      if (!from) continue;
      const now = performance.now(), at = Math.max(now, this.nextInto);
      if (!this.engine.fly(id, 1, from, at - now)) continue;
      this.nextInto = at + STAGGER_MS;
      flew = true;
    }
    // the first link into an empty menu: the dot shows when its ember arrives
    if (flew && moves.menuWasEmpty) {
      const dot = this.refs.acts.current?.querySelector<HTMLElement>(".k-more-dot");
      if (dot) dot.dataset.wait = "";
    }
    for (const id of moves.out) this.engine.fly(id, -1, () => this.link(id));
  }

  /** Reduced motion turned on, or the list goes: every flight, glide and glow ends now, the links and the dot show. */
  still(): void {
    this.engine.cancel();
    for (const a of this.glides.values()) a.cancel();
    this.glides.clear();
    this.nudge?.cancel();
    this.glow?.cancel();
    this.nudge = this.glow = null;
    const dot = this.refs.acts.current?.querySelector<HTMLElement>(".k-more-dot");
    if (dot) delete dot.dataset.wait;
  }

  /** The list goes (also a StrictMode remount): `still`, and no frame is awaited any more. */
  stop(): void {
    this.still();
    if (this.settle) cancelAnimationFrame(this.settle);
    this.settle = 0;
  }

  // ---- GenieHost ----

  more(): Box | null {
    const el = this.moreEl();
    if (el) return boxOf(el.getBoundingClientRect());
    const was = this.moreAt, a = was && this.refs.acts.current?.getBoundingClientRect();
    return was && a ? { ...was, left: a.right + was.left, top: a.top + was.top } : null;
  }

  link(id: string): Box | null {
    const el = this.linkEl(id);
    return el ? boxOf(el.getBoundingClientRect()) : null;
  }

  sprite(id: string, box: Box): Sprite | null {
    const m = this.refs.measure.current?.querySelector<HTMLElement>(`[data-link="${id}"]`);
    const text = m?.textContent;
    if (!m || !text) return null;
    const cs = getComputedStyle(m), tokens = getComputedStyle(this.refs.bar.current ?? m);
    const font = `${cs.fontStyle} ${cs.fontWeight} ${cs.fontSize} ${cs.fontFamily}`;
    const base = this.baselines.get(id) ?? baselineIn(m);
    // the real link's underline: its colour, offset from the baseline, and thickness
    const line = { color: cs.textDecorationColor, offset: parseFloat(cs.textUnderlineOffset) || 0, thick: parseFloat(cs.textDecorationThickness) || 1 };
    const ember = tokens.getPropertyValue("--k-ember-300").trim(), glow = tokens.getPropertyValue("--k-ember-500").trim();
    const dpr = window.devicePixelRatio || 1, w = box.width + PAD * 2, h = box.height + PAD * 2;
    const paint = (color: string, lit: boolean) => {
      const c = document.createElement("canvas");
      c.width = Math.ceil(w * dpr);
      c.height = Math.ceil(h * dpr);
      const g = c.getContext("2d");
      if (!g) return c;
      g.scale(dpr, dpr);
      g.font = font;
      g.textBaseline = "alphabetic";
      if (lit) { g.shadowColor = glow; g.shadowBlur = 3; }
      g.fillStyle = color;
      g.fillText(text, PAD, PAD + base);
      g.shadowBlur = 0;
      g.fillStyle = lit ? color : line.color;
      g.fillRect(PAD, PAD + base + line.offset, g.measureText(text).width, line.thick);
      return c;
    };
    return { w, h, plain: paint(cs.color, false), ember: paint(ember, true) };
  }

  palette(): Palette {
    const s = getComputedStyle(this.refs.bar.current ?? document.documentElement);
    const v = (name: string) => s.getPropertyValue(name).trim();
    return { core: withAlpha(v("--k-ember-300"), 1), mid: withAlpha(v("--k-ember-400"), 0.85), edge: withAlpha(v("--k-ember-500"), 0) };
  }

  frame(draw: ((g: CanvasRenderingContext2D) => void) | null): void {
    const c = this.refs.fx.current, acts = this.refs.acts.current, bar = this.refs.bar.current;
    if (!c) return;
    if (!draw || !acts || !bar) {
      if (c.width || c.height) { c.width = 0; c.height = 0; }
      if (this.fxAt) { c.style.visibility = "hidden"; this.fxAt = ""; }
      return;
    }
    // over the links' row only: the actions group's box, a little above and below. Every box is read before anything is
    // written, and the canvas's place and size are written only when they change, so a frame lays the page out once
    // (also while the window is resized)
    const a = acts.getBoundingClientRect(), b = bar.getBoundingClientRect();
    const x = a.left, y = a.top - REACH, w = a.width, h = a.height + REACH * 2;
    const left = x - b.left - bar.clientLeft, top = y - b.top - bar.clientTop;
    const dpr = window.devicePixelRatio || 1, W = Math.round(w * dpr), H = Math.round(h * dpr);
    const at = `${left} ${top} ${w} ${h}`;
    if (at !== this.fxAt) {
      Object.assign(c.style, { left: `${left}px`, top: `${top}px`, width: `${w}px`, height: `${h}px`, visibility: "visible" });
      this.fxAt = at;
    }
    if (c.width !== W) c.width = W;
    if (c.height !== H) c.height = H;
    const g = c.getContext("2d");
    if (!g) return;
    g.setTransform(1, 0, 0, 1, 0, 0);
    g.clearRect(0, 0, W, H);
    // page coordinates: the canvas's top left is (x, y)
    g.setTransform(dpr, 0, 0, dpr, -x * dpr, -y * dpr);
    draw(g);
  }

  hideLink(id: string): void {
    const el = this.linkEl(id);
    if (el) { el.style.transition = "none"; el.style.opacity = "0"; }
  }

  revealLink(id: string, ms: number): void {
    const el = this.linkEl(id);
    if (el) { el.style.transition = `opacity ${Math.round(ms)}ms linear`; el.style.opacity = "1"; }
  }

  showLink(id: string): void {
    const el = this.linkEl(id);
    if (el) { el.style.transition = ""; el.style.opacity = ""; }
  }

  arrive(): void {
    const dot = this.refs.acts.current?.querySelector<HTMLElement>(".k-more-dot");
    if (dot) delete dot.dataset.wait;
    const btn = this.moreEl();
    if (!btn?.animate) return;
    const s = getComputedStyle(btn), lit = s.getPropertyValue("--k-ember-300").trim(), fire = s.getPropertyValue("--k-ember-500").trim(), color = s.color;
    // a slight nudge for every ember that arrives
    this.nudge?.cancel();
    this.nudge = btn.animate([{ transform: "scale(1)", color }, { transform: "scale(1.06)", color: lit, offset: 0.4 }, { transform: "scale(1)", color }],
      { duration: 320, easing: "cubic-bezier(.3,1.6,.5,1)" });
    // one soft glow for embers arriving together: one not begun yet waits for the last of them, one glowing stays alone
    const g = this.glow;
    if (g && g.playState === "running" && Number(g.currentTime ?? 0) >= GLOW_DELAY) return;
    g?.cancel();
    const on = { background: withAlpha(fire, 0.08), boxShadow: `inset 0 0 0 1px ${withAlpha(fire, 0.33)}`, color: lit };
    this.glow = btn.animate([{ ...on, offset: 0 }, { ...on, offset: 0.2 }, { background: withAlpha(fire, 0), boxShadow: `inset 0 0 0 1px ${withAlpha(fire, 0)}`, color, offset: 1 }],
      { duration: 900, delay: GLOW_DELAY, easing: "ease-out" });
  }
}

/** How far to move boxes seen in one row so that they all lie within `row` across (0: they do). */
export function intoRow(boxes: readonly Box[], row: { left: number; right: number }): number {
  if (!boxes.length) return 0;
  const lo = Math.min(...boxes.map((b) => b.left)), hi = Math.max(...boxes.map((b) => b.left + b.width));
  if (lo < row.left - 0.5) return row.left - lo;
  if (hi > row.right + 0.5) return Math.max(row.right - hi, row.left - lo);
  return 0;
}

/** Where the text's baseline lies below `el`'s top: a zero-size inline box sits on it. */
function baselineIn(el: HTMLElement): number {
  const text = el.querySelector<HTMLElement>(".k-link") ?? el;
  const probe = document.createElement("span");
  probe.style.cssText = "display:inline-block;width:0;height:0;vertical-align:baseline";
  text.appendChild(probe);
  const at = probe.getBoundingClientRect().top - el.getBoundingClientRect().top;
  probe.remove();
  return at;
}

/** The genie on MainList's bar: `links` the bar has, `inline` those on it now. */
export function useBarGenie(refs: GenieRefs, links: readonly string[], inline: readonly string[]): void {
  const genie = useRef<BarGenie | null>(null);
  genie.current ??= new BarGenie(refs);
  // every commit: a change of what is on the bar flies, and every place is noted (the bar's fit, declared before this,
  // has only asked for its next step by then)
  useLayoutEffect(() => genie.current!.commit(links, inline));
  useEffect(() => {
    const g = genie.current!, bar = refs.bar.current;
    // the window moves: places as seen in each frame, for a link that leaves in the next one
    const seen = typeof ResizeObserver === "undefined" || !bar ? null : new ResizeObserver(() => g.record());
    if (bar) seen?.observe(bar);
    const q = window.matchMedia?.(MOTION);
    const changed = () => { if (q?.matches) g.still(); };
    q?.addEventListener?.("change", changed);
    return () => {
      seen?.disconnect();
      q?.removeEventListener?.("change", changed);
      g.stop();
    };
  }, [refs.bar]);
}
