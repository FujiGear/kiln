// The main list bar's "genie" (HadToRegister's idea; the owner and HadToRegister approved the mock 12-02 ~12:16 pm,
// dev32/out/mods-bar-mock/genie.html). A link that no longer fits goes on one eased path (~0.6 s) into the More button:
// it shrinks and flattens from the first frame, warms to ember and fades by 60 % of the way, and a small ember with a
// short soft trail grows out of the collapse and travels the rest alone into the button, which it follows while the
// window still moves (the button's live box, every frame). The button nudges and glows once, then keeps its dot.
// Widening, the reverse: the ember leaves the button, opens into the link's text where the link now is (looked up by its
// id every frame), and the real link fades in over the last 14 % while the drawn copy fades out. The other links wait
// 240 ms, then glide to their places. Drawn on a canvas under the bar's links (pages/mods/barMore.tsx places it).
// This file: the timing and shapes (no DOM), what flies when (GenieWatch), and the flights' loop (GenieEngine, with
// its page side behind GenieHost).

export interface Box { left: number; top: number; width: number; height: number }

/** One flight's time (ms). */
export const FLIGHT_MS = 620;
/** Links leaving in one change start this far apart (ms). */
export const STAGGER_MS = 60;
/** The other links: they wait, then glide to their new places (FLIP), so they never run over the collapsing text. */
export const GLIDE = { delay: 240, duration: 420, easing: "cubic-bezier(.2,.8,.2,1)" } as const;
/** Into …: the button nudges and glows when the flight is this far through its time. */
export const ARRIVE_AT = 0.9;
/** Out of …: the real link fades in from this far through the flight's time, over the rest of it. */
export const REVEAL_FROM = 0.86;

export const clamp = (x: number, lo = 0, hi = 1) => Math.max(lo, Math.min(hi, x));
/** Cubic in-out: the path's pace. */
export const inOut = (t: number) => (t < 0.5 ? 4 * t * t * t : 1 - Math.pow(-2 * t + 2, 3) / 2);
/** Smoothstep: the fades. */
export const smooth = (t: number) => t * t * (3 - 2 * t);

/** The point at path position `t` (0: the link's place, 1: the More button): one eased path, lifted a little (at most
 *  6 px) in the middle, between the two boxes' centres. */
export function pathAt(from: Box, to: Box, t: number): { x: number; y: number } {
  const fx = from.left + from.width / 2, fy = from.top + from.height / 2;
  const tx = to.left + to.width / 2, ty = to.top + to.height / 2;
  const m = inOut(t), lift = Math.sin(Math.PI * m) * Math.min(6, Math.abs(tx - fx) * 0.02);
  return { x: fx + (tx - fx) * m, y: fy + (ty - fy) * m - lift };
}

export interface Pose {
  /** Path position, 0 (the link's place) to 1 (the button). */
  p: number;
  /** The text while it is still seen: its scale and how much of its plain and its ember picture shows. */
  text: { sx: number; sy: number; plain: number; ember: number } | null;
  /** The ember while it is seen: its size (0..1) and alpha. */
  ember: { size: number; alpha: number } | null;
}

/** What one flight draws at `raw` (0..1 of its time). `dir` 1: into …, -1: out of … (the same path backwards). */
export function pose(dir: 1 | -1, raw: number): Pose {
  const p = dir > 0 ? clamp(raw) : 1 - clamp(raw);
  // the text collapses over the first 60 % of the path; out of …, the drawn copy gives way to the real link at the end
  const c = clamp(p / 0.6), land = dir < 0 ? smooth(clamp(p / 0.14)) : 1;
  let text: Pose["text"] = null;
  if (c < 1) {
    const k = inOut(c), seen = 1 - smooth(clamp((c - 0.55) / 0.45)), warm = smooth(clamp(c * 1.4));
    text = { sx: 1 - 0.94 * k, sy: 1 - 0.7 * k, plain: land * seen * (1 - warm), ember: land * seen * warm };
  }
  // the ember grows out of the collapse and fades into the button
  const size = smooth(clamp((c - 0.45) / 0.4)), alpha = 1 - smooth(clamp((p - 0.88) / 0.12));
  return { p, text, ember: size > 0 && alpha > 0 ? { size, alpha } : null };
}

// ---- what flies when ----

export interface BarState {
  /** The bar's links (the ones it has now: Check for updates only with mods, Catalog only with Nexus Mods). */
  links: readonly string[];
  /** Those on the bar, the rest being in the More menu. */
  inline: readonly string[];
}
export interface Moves {
  /** Links that went into the menu, in the bar's order. */
  into: string[];
  /** Links that came back out of it. */
  out: string[];
  /** The menu held no bar link before (its dot appears when the first one arrives). */
  menuWasEmpty: boolean;
}
const NONE: Moves = { into: [], out: [], menuWasEmpty: false };

/** Follows the bar commit by commit and says which links fly. Nothing for the bar as it opens or when its own links
 *  change (the list's mods or the Nexus catalog came in: Check for updates shows with the first mod and can push Catalog
 *  in), until a frame has been painted (`painted`), so the steps the bar takes to fit itself before that frame never
 *  fly; nothing under reduced motion; and the same bar again is no news (nothing plays twice). */
export class GenieWatch {
  private last: { links: string; inline: readonly string[] } | null = null;
  private settling = true;

  commit(now: BarState, reducedMotion: boolean): Moves {
    const before = this.last, links = now.links.join("\n");
    this.last = { links, inline: [...now.inline] };
    if (!before || before.links !== links) {
      this.settling = true;
      return NONE;
    }
    if (this.settling || reducedMotion) return NONE;
    return { into: now.links.filter((l) => before.inline.includes(l) && !now.inline.includes(l)), out: now.inline.filter((l) => !before.inline.includes(l)),
      menuWasEmpty: now.links.every((l) => before.inline.includes(l)) };
  }

  /** A frame of the bar was painted: from here on, its changes fly. */
  painted(): void {
    this.settling = false;
  }

  /** Waiting for a painted frame (`painted`) before changes fly. */
  get waiting(): boolean {
    return this.settling;
  }
}

// ---- the flights ----

/** A link's text as pictures, the size of its place on the bar plus `pad` around: plain and in ember. */
export interface Sprite { w: number; h: number; plain: CanvasImageSource; ember: CanvasImageSource }
export interface Palette { core: string; mid: string; edge: string }

/** The page side of the genie: live boxes, the canvas, the real links. Every box is looked up when asked (the bar
 *  re-renders and moves while the window is resized: a box or an element kept from before would be stale). */
export interface GenieHost {
  /** The More button's box now, or where it was last seen when it is gone (the last link back emptied its menu). */
  more(): Box | null;
  /** The bar link `id`'s place now (null: not on the bar). */
  link(id: string): Box | null;
  /** `id`'s text as pictures for a place of `box`'s size. */
  sprite(id: string, box: Box): Sprite | null;
  /** The ember's colours (the theme's ember tokens). */
  palette(): Palette;
  /** Lays the canvas over the links' row, clears it and lets `draw` paint in page coordinates; null: no flight, the
   *  canvas takes no memory. */
  frame(draw: ((g: CanvasRenderingContext2D) => void) | null): void;
  /** Out of …: the real link stays unseen until its copy lands, */
  hideLink(id: string): void;
  /** then fades in over `ms`, */
  revealLink(id: string, ms: number): void;
  /** and is itself again (also when its flight is cancelled). */
  showLink(id: string): void;
  /** Into …: the ember reached the button (it nudges, glows once, keeps its dot). */
  arrive(): void;
}

export interface Clock {
  now(): number;
  request(f: (t: number) => void): number;
  cancel(id: number): void;
}
const pageClock: Clock = {
  now: () => performance.now(),
  request: (f) => requestAnimationFrame(f),
  cancel: (id) => cancelAnimationFrame(id),
};

interface Flight {
  id: string;
  dir: 1 | -1;
  /** The link's end of the path (into: where it was; out: where it lands, live). */
  from: () => Box | null;
  t0: number;
  sprite: Sprite | null;
  arrived: boolean;
  revealed: boolean;
}

/** The flights on one bar: one per link at a time, all drawn on the host's canvas by one frame loop that ends with the
 *  last flight (and with `cancel`). */
export class GenieEngine {
  private flights: Flight[] = [];
  private loop = 0;
  /** The More button's last box, for a frame it is not there (the menu re-rendering). */
  private lastMore: Box | null = null;

  constructor(private host: GenieHost, private clock: Clock = pageClock) {}

  /** Flies `id`: into … from `from` (its place before it left), or out of … to its place now. `delay`: ms before it
   *  sets off (links leaving together go one after another); until then its copy waits where it was. False: no More
   *  button to fly from or to was ever seen, so nothing flies and the link is left as it is (never hidden). */
  fly(id: string, dir: 1 | -1, from: () => Box | null, delay = 0): boolean {
    const more = this.host.more() ?? this.lastMore;
    if (!more) return false;
    this.lastMore = more;
    const old = this.flights.findIndex((f) => f.id === id);
    if (old >= 0) this.flights.splice(old, 1);
    const at = from();
    this.flights.push({ id, dir, from, t0: this.clock.now() + delay, sprite: at ? this.host.sprite(id, at) : null, arrived: false, revealed: false });
    if (dir < 0) this.host.hideLink(id);
    if (!this.loop) this.loop = this.clock.request(this.tick);
    return true;
  }

  /** Links in flight now. */
  get flying(): string[] {
    return this.flights.map((f) => f.id);
  }

  /** Every flight ends now: the links coming out show at once, the canvas empties, the loop stops. Nothing plays later. */
  cancel(): void {
    if (this.loop) this.clock.cancel(this.loop);
    this.loop = 0;
    const out = this.flights.filter((f) => f.dir < 0).map((f) => f.id);
    this.flights = [];
    for (const id of out) this.host.showLink(id);
    this.host.frame(null);
  }

  private tick = (now: number) => {
    this.loop = 0;
    // the page as it is first (every box), then what changes it: the canvas, then the links and the button
    const more = this.host.more() ?? this.lastMore;
    if (more) this.lastMore = more;
    const seen = this.flights.map((f) => ({ f, raw: clamp((now - f.t0) / FLIGHT_MS), from: f.from() ?? (f.dir < 0 ? more : null) }));
    this.flights = seen.filter((s) => s.raw < 1).map((s) => s.f);
    if (!this.flights.length) this.host.frame(null);
    else {
      const palette = this.host.palette();
      const drawn = more ? seen.filter((s) => s.raw < 1 && s.from) : [];
      this.host.frame((g) => { for (const d of drawn) drawFlight(g, d.f, d.raw, d.from!, more!, palette); });
    }
    for (const { f, raw } of seen) {
      if (f.dir > 0 && !f.arrived && raw > ARRIVE_AT) {
        f.arrived = true;
        this.host.arrive();
      }
      if (f.dir < 0 && !f.revealed && raw > REVEAL_FROM) {
        f.revealed = true;
        this.host.revealLink(f.id, FLIGHT_MS * (1 - REVEAL_FROM));
      }
      if (f.dir < 0 && raw >= 1) this.host.showLink(f.id);
    }
    if (this.flights.length && !this.loop) this.loop = this.clock.request(this.tick);
  };
}

/** One flight's frame: the shrinking, warming text, then the ember with its short soft trail. */
function drawFlight(g: CanvasRenderingContext2D, f: Flight, raw: number, from: Box, to: Box, palette: Palette) {
  const { p, text, ember } = pose(f.dir, raw);
  const pos = pathAt(from, to, p);
  if (text && f.sprite) {
    const w = f.sprite.w * text.sx, h = f.sprite.h * text.sy;
    g.globalAlpha = text.plain;
    if (text.plain > 0) g.drawImage(f.sprite.plain, pos.x - w / 2, pos.y - h / 2, w, h);
    g.globalAlpha = text.ember;
    if (text.ember > 0) g.drawImage(f.sprite.ember, pos.x - w / 2, pos.y - h / 2, w, h);
  }
  if (ember) {
    for (let j = 10; j >= 0; j--) {
      const q = pathAt(from, to, Math.max(0, p - j * 0.01)), r = (2.6 - j * 0.16) * ember.size * 3.2;
      const glow = g.createRadialGradient(q.x, q.y, 0, q.x, q.y, r);
      glow.addColorStop(0, palette.core);
      glow.addColorStop(0.3, palette.mid);
      glow.addColorStop(1, palette.edge);
      g.globalAlpha = ember.alpha * (j ? 0.16 * (1 - j / 11) : 1);
      g.fillStyle = glow;
      g.beginPath();
      g.arc(q.x, q.y, r, 0, Math.PI * 2);
      g.fill();
    }
  }
  g.globalAlpha = 1;
}

/** "#rrggbb" or "#rrggbbaa" (a theme token's value) at `alpha` times its own, as rgba(); another colour as it is. */
export function withAlpha(hex: string, alpha: number): string {
  const m = /^#?([0-9a-f]{6})([0-9a-f]{2})?$/i.exec(hex.trim());
  if (!m) return hex.trim();
  const n = parseInt(m[1], 16), a = m[2] ? parseInt(m[2], 16) / 255 : 1;
  return `rgba(${(n >> 16) & 255}, ${(n >> 8) & 255}, ${n & 255}, ${+(a * alpha).toFixed(3)})`;
}
