// The main list bar's genie (src/pages/mods/barGenie.ts, HadToRegister 12-02, mock dev32/out/mods-bar-mock/genie.html):
// what flies when (only a change of what is on the bar, after a painted frame, never under reduced motion, never twice),
// which way, the shapes over a flight's time, and the flights' loop (one frame loop, ended with the last flight or at
// once by `cancel`, after which nothing plays).
import { expect, test } from "bun:test";
import { ARRIVE_AT, FLIGHT_MS, GenieEngine, GenieWatch, REVEAL_FROM, pathAt, pose, withAlpha, type Box, type Clock, type GenieHost } from "../src/pages/mods/barGenie";

const LINKS = ["updates", "order", "engines", "catalog"];

// ---- GenieWatch ----

/** A watch that has seen the bar painted with `inline` on it. */
function painted(inline: string[], links = LINKS) {
  const w = new GenieWatch();
  w.commit({ links, inline }, false);
  w.painted();
  return w;
}

test("nothing flies for the bar as it opens, nor for the steps it takes to fit itself before its first frame", () => {
  const w = new GenieWatch();
  expect(w.commit({ links: LINKS, inline: LINKS }, false).into).toEqual([]);
  expect(w.waiting).toBe(true);
  // the fit, one link a commit, all before a frame was painted
  for (const inline of [LINKS.slice(0, 3), LINKS.slice(0, 2)]) {
    const m = w.commit({ links: LINKS, inline }, false);
    expect([m.into, m.out]).toEqual([[], []]);
  }
  w.painted();
  expect(w.waiting).toBe(false);
  expect(w.commit({ links: LINKS, inline: LINKS.slice(0, 2) }, false).into).toEqual([]);
});

test("a link that leaves the bar flies into the menu, one that comes back flies out of it", () => {
  const w = painted(LINKS);
  expect(w.commit({ links: LINKS, inline: ["updates", "order", "engines"] }, false)).toEqual({ into: ["catalog"], out: [], menuWasEmpty: true });
  // two at once, in the bar's order; the menu had one already
  expect(w.commit({ links: LINKS, inline: ["updates"] }, false)).toEqual({ into: ["order", "engines"], out: [], menuWasEmpty: false });
  expect(w.commit({ links: LINKS, inline: ["updates", "order"] }, false)).toEqual({ into: [], out: ["order"], menuWasEmpty: false });
  expect(w.commit({ links: LINKS, inline: LINKS }, false)).toEqual({ into: [], out: ["engines", "catalog"], menuWasEmpty: false });
});

test("the same bar again is no news: nothing plays twice", () => {
  const w = painted(LINKS);
  expect(w.commit({ links: LINKS, inline: LINKS.slice(0, 3) }, false).into).toEqual(["catalog"]);
  for (let i = 0; i < 3; i++) {
    const m = w.commit({ links: LINKS, inline: LINKS.slice(0, 3) }, false);
    expect([m.into, m.out]).toEqual([[], []]);
  }
});

test("nothing flies when the bar's own links change (the mods came in: Check for updates pushed Catalog in), until painted", () => {
  const w = painted(["order", "engines", "catalog"], ["order", "engines", "catalog"]);
  const m = w.commit({ links: LINKS, inline: ["updates", "order", "engines"] }, false);
  expect([m.into, m.out]).toEqual([[], []]);
  expect(w.waiting).toBe(true);
  expect(w.commit({ links: LINKS, inline: ["updates", "order"] }, false).into).toEqual([]);
  w.painted();
  // from here on the window decides
  expect(w.commit({ links: LINKS, inline: ["updates"] }, false).into).toEqual(["order"]);
});

test("nothing flies under reduced motion, and what changed meanwhile does not play when motion comes back", () => {
  const w = painted(LINKS);
  for (const inline of [LINKS.slice(0, 3), LINKS.slice(0, 2)]) expect(w.commit({ links: LINKS, inline }, true)).toEqual({ into: [], out: [], menuWasEmpty: false });
  // motion back: the bar as it is now is no news
  expect(w.commit({ links: LINKS, inline: LINKS.slice(0, 2) }, false).into).toEqual([]);
  expect(w.commit({ links: LINKS, inline: LINKS.slice(0, 1) }, false).into).toEqual(["order"]);
});

// ---- the shapes ----

test("into …: the text shrinks and flattens from the first frame, warms to ember, and is gone by 60 % of the way", () => {
  expect(pose(1, 0).text).toEqual({ sx: 1, sy: 1, plain: 1, ember: 0 });
  const early = pose(1, 0.05).text!;
  expect(early.sx).toBeLessThan(1);
  expect(early.sy).toBeLessThan(1);
  // flatter than narrow: x goes to 6 %, y to 30 %
  const late = pose(1, 0.55).text!;
  expect(late.sy).toBeGreaterThan(late.sx);
  // warm by mid-collapse, fading by the end of it
  const mid = pose(1, 0.3).text!;
  expect(mid.ember).toBeGreaterThan(mid.plain);
  expect(late.plain + late.ember).toBeLessThan(0.5);
  expect(pose(1, 0.6).text).toBeNull();
});

test("into …: the ember grows out of the collapse and is one before it reaches the menu, then fades into the button", () => {
  expect(pose(1, 0.2).ember).toBeNull();
  expect(pose(1, 0.4).ember!.size).toBeGreaterThan(0);
  expect(pose(1, 0.4).text).not.toBeNull();
  // the last stretch: the ember alone, whole
  for (const raw of [0.6, 0.7, 0.8, 0.88]) {
    const { text, ember } = pose(1, raw);
    expect(text).toBeNull();
    expect(ember).toEqual({ size: 1, alpha: 1 });
  }
  expect(pose(1, 0.95).ember!.alpha).toBeLessThan(1);
  expect(pose(1, 1).ember).toBeNull();
});

test("out of …: the same path backwards, and the drawn text gives way to the real link over the last 14 %", () => {
  for (const raw of [0, 0.3, 0.7, 1]) expect(pose(-1, raw).p).toBeCloseTo(1 - raw);
  expect(pose(-1, 0.05).ember).not.toBeNull();
  expect(pose(-1, 0.05).text).toBeNull();
  // before the landing the copy is whole
  const before = pose(-1, REVEAL_FROM).text!;
  expect(before.plain + before.ember).toBeCloseTo(pose(1, 1 - REVEAL_FROM).text!.plain + pose(1, 1 - REVEAL_FROM).text!.ember);
  const landing = pose(-1, 0.93).text!;
  expect(landing.plain).toBeLessThan(before.plain);
  expect(landing.plain).toBeGreaterThan(0);
  expect(pose(-1, 1).text!.plain).toBe(0);
  expect(pose(-1, 1).text!.sx).toBe(1);
});

test("the path: from the link's centre to the button's, lifted a little in the middle", () => {
  const from: Box = { left: 0, top: 10, width: 60, height: 20 }, to: Box = { left: 400, top: 10, width: 32, height: 32 };
  const start = pathAt(from, to, 0), end = pathAt(from, to, 1);
  expect([start.x, start.y]).toEqual([30, 20]);
  expect(end.x).toBeCloseTo(416);
  expect(end.y).toBeCloseTo(26);
  const mid = pathAt(from, to, 0.5);
  expect(mid.y).toBeLessThan(23);
  expect(mid.y).toBeGreaterThanOrEqual(23 - 6);
});

test("a theme colour at an alpha", () => {
  expect(withAlpha("#ff8800", 0.5)).toBe("rgba(255, 136, 0, 0.5)");
  expect(withAlpha(" #FF880080 ", 1)).toBe("rgba(255, 136, 0, 0.502)");
  expect(withAlpha("rgb(1, 2, 3)", 0.5)).toBe("rgb(1, 2, 3)");
});

// ---- the flights' loop ----

/** A frame clock: `step(t)` runs the frame requested before it at time t. */
function frames() {
  let t = 0, next = 1;
  const queued = new Map<number, (t: number) => void>();
  const clock: Clock = {
    now: () => t,
    request: (f) => { queued.set(next, f); return next++; },
    cancel: (id) => { queued.delete(id); },
  };
  return {
    clock,
    get pending() { return queued.size; },
    step(at: number) {
      t = at;
      const run = [...queued.values()];
      queued.clear();
      for (const f of run) f(at);
    },
    /** Frames every 16 ms up to `until`. */
    run(from: number, until: number) {
      for (let at = from; at <= until; at += 16) this.step(at);
    },
  };
}

/** A canvas context that notes what was drawn. */
function pen() {
  const drawn: string[] = [];
  const g = {
    globalAlpha: 1,
    fillStyle: "" as unknown,
    drawImage: () => drawn.push("text"),
    createRadialGradient: () => ({ addColorStop: () => {} }),
    beginPath: () => {},
    arc: () => drawn.push("ember"),
    fill: () => {},
  };
  return { g: g as unknown as CanvasRenderingContext2D, drawn };
}

/** A page side that notes what was asked of it. */
function host(boxes: Record<string, Box | null> = {}) {
  const calls: string[] = [];
  let last: ((g: CanvasRenderingContext2D) => void) | null = null;
  const h: GenieHost = {
    more: () => ({ left: 500, top: 0, width: 32, height: 32 }),
    link: (id) => boxes[id] ?? { left: 100, top: 6, width: 60, height: 20 },
    sprite: (_id, box) => ({ w: box.width + 12, h: box.height + 12, plain: {} as CanvasImageSource, ember: {} as CanvasImageSource }),
    palette: () => ({ core: "#fff", mid: "#f80", edge: "rgba(0,0,0,0)" }),
    frame: (draw) => { last = draw; if (!draw) calls.push("frame:none"); },
    hideLink: (id) => calls.push(`hide:${id}`),
    revealLink: (id, ms) => calls.push(`reveal:${id}:${Math.round(ms)}`),
    showLink: (id) => calls.push(`show:${id}`),
    arrive: () => calls.push("arrive"),
  };
  return {
    h, calls,
    /** What the last frame drew ([] for none). */
    draws() {
      if (!last) return [];
      const p = pen();
      last(p.g);
      return p.drawn;
    },
  };
}
const at = (box: Box) => () => box;
const PLACE: Box = { left: 100, top: 6, width: 60, height: 20 };

test("into …: one flight, drawn every frame, arrives once, and its loop ends with it (the canvas emptied)", () => {
  const f = frames(), page = host(), e = new GenieEngine(page.h, f.clock);
  e.fly("catalog", 1, at(PLACE));
  expect(page.calls).toEqual([]);
  f.step(0);
  expect(page.draws()).toEqual(["text"]);
  f.run(16, Math.floor(FLIGHT_MS * ARRIVE_AT));
  expect(page.calls).toEqual([]);
  // near the button: the ember alone
  expect(page.draws().every((d) => d === "ember")).toBe(true);
  f.run(Math.floor(FLIGHT_MS * ARRIVE_AT) + 16, FLIGHT_MS + 32);
  expect(page.calls).toEqual(["arrive", "frame:none"]);
  expect(e.flying).toEqual([]);
  expect(f.pending).toBe(0);
  // nothing more
  f.run(FLIGHT_MS + 48, FLIGHT_MS * 3);
  expect(page.calls).toEqual(["arrive", "frame:none"]);
});

test("out of …: the real link stays unseen until its copy lands, then fades in over the last 14 % and is itself again", () => {
  const f = frames(), page = host(), e = new GenieEngine(page.h, f.clock);
  e.fly("engines", -1, at(PLACE));
  expect(page.calls).toEqual(["hide:engines"]);
  f.run(0, Math.floor(FLIGHT_MS * REVEAL_FROM));
  expect(page.calls).toEqual(["hide:engines"]);
  f.run(Math.floor(FLIGHT_MS * REVEAL_FROM) + 16, FLIGHT_MS + 32);
  expect(page.calls).toEqual(["hide:engines", `reveal:engines:${Math.round(FLIGHT_MS * (1 - REVEAL_FROM))}`, "frame:none", "show:engines"]);
  expect(f.pending).toBe(0);
});

test("out of …: the landing place is looked up every frame (the bar moves while the window is resized)", () => {
  const f = frames(), page = host();
  let place = PLACE;
  const asked: number[] = [];
  const e = new GenieEngine(page.h, f.clock);
  e.fly("order", -1, () => { asked.push(place.left); return place; });
  f.step(0);
  place = { ...PLACE, left: 140 };
  f.step(16);
  expect(asked.slice(-2)).toEqual([100, 140]);
});

test("links leaving together: one loop for all, each set off in turn, each arrives once", () => {
  const f = frames(), page = host(), e = new GenieEngine(page.h, f.clock);
  e.fly("engines", 1, at(PLACE));
  e.fly("catalog", 1, at({ ...PLACE, left: 200 }), 60);
  expect(f.pending).toBe(1);
  // the second waits where it was: the first warming (its plain and its ember picture), the second plain, whole
  f.step(50);
  expect(page.draws()).toEqual(["text", "text", "text"]);
  f.run(66, FLIGHT_MS + 10);
  expect(e.flying).toEqual(["catalog"]);
  expect(page.calls).toEqual(["arrive", "arrive"]);
  f.run(FLIGHT_MS + 26, FLIGHT_MS + 100);
  expect(page.calls).toEqual(["arrive", "arrive", "frame:none"]);
  expect(f.pending).toBe(0);
});

test("a link that turns back in flight has one flight, the new one", () => {
  const f = frames(), page = host(), e = new GenieEngine(page.h, f.clock);
  e.fly("catalog", 1, at(PLACE));
  f.run(0, 300);
  e.fly("catalog", -1, at(PLACE));
  expect(e.flying).toEqual(["catalog"]);
  f.run(316, 300 + FLIGHT_MS + 32);
  // the flight into … never arrived
  expect(page.calls.filter((c) => c === "arrive")).toEqual([]);
  expect(page.calls.at(-1)).toBe("show:catalog");
  expect(f.pending).toBe(0);
});

test("cancel ends every flight at once: the links coming out show, the canvas empties, nothing plays later", () => {
  const f = frames(), page = host(), e = new GenieEngine(page.h, f.clock);
  e.fly("catalog", 1, at(PLACE));
  e.fly("order", -1, at(PLACE));
  f.run(0, 200);
  e.cancel();
  expect(page.calls).toEqual(["hide:order", "show:order", "frame:none"]);
  expect(e.flying).toEqual([]);
  expect(f.pending).toBe(0);
  f.run(216, FLIGHT_MS * 3);
  expect(page.calls).toEqual(["hide:order", "show:order", "frame:none"]);
  // and again: harmless
  e.cancel();
  expect(f.pending).toBe(0);
});

test("a link with no place to fly from is not drawn, and its flight still ends", () => {
  const f = frames(), page = host(), e = new GenieEngine(page.h, f.clock);
  e.fly("catalog", 1, () => null);
  f.step(0);
  expect(page.draws()).toEqual([]);
  f.run(16, FLIGHT_MS + 32);
  expect(f.pending).toBe(0);
  expect(page.calls.at(-1)).toBe("frame:none");
});

test("each frame reads every box before it draws or changes the page (one layout a frame, also while the window is resized)", () => {
  const f = frames(), log: string[] = [];
  const page = host();
  const h: GenieHost = {
    ...page.h,
    more: () => { log.push("read"); return page.h.more(); },
    link: (id) => { log.push("read"); return page.h.link(id); },
    frame: (draw) => { log.push("write"); page.h.frame(draw); },
    arrive: () => log.push("write"),
    revealLink: () => log.push("write"),
    showLink: () => log.push("write"),
    hideLink: () => {},
  };
  const e = new GenieEngine(h, f.clock);
  e.fly("catalog", 1, () => { log.push("read"); return PLACE; });
  e.fly("order", -1, () => h.link("order"));
  for (let at = 0; at <= FLIGHT_MS + 32; at += 16) {
    log.length = 0;
    f.step(at);
    if (!log.length) continue;
    const firstWrite = log.indexOf("write");
    expect(log.lastIndexOf("read"), `${at} ms: ${log}`).toBeLessThan(firstWrite < 0 ? Infinity : firstWrite);
  }
});

test("no More button ever seen: nothing flies, and a link coming back is never hidden", () => {
  const f = frames(), page = host();
  let more: Box | null = null;
  const e = new GenieEngine({ ...page.h, more: () => more }, f.clock);
  expect(e.fly("catalog", -1, at(PLACE))).toBe(false);
  expect(e.fly("engines", 1, at(PLACE))).toBe(false);
  expect([page.calls, e.flying, f.pending]).toEqual([[], [], 0]);
  // seen once: from then on its last place serves, also when it is gone again
  more = { left: 500, top: 0, width: 32, height: 32 };
  expect(e.fly("engines", 1, at(PLACE))).toBe(true);
  more = null;
  expect(e.fly("catalog", -1, at(PLACE))).toBe(true);
  expect(page.calls).toEqual(["hide:catalog"]);
  f.step(100);
  expect(page.draws().length).toBeGreaterThan(0);
});
