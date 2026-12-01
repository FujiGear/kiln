// Box zones (0.2.0-dev.32.3, AlphaNovaLight; Kiln.Admin dev32/zones-shape): the zone form's shape (a sphere, or an
// axis-aligned box with a size per side, 1 to 4000 m), what zones_add gets for each, the box editor's handle math
// (src/admin/map/zonebox.ts) and the browser mock keeping Kiln.Admin's shape rules (docs/kiln/launcher/admin-protocol.md).
import { expect, test } from "bun:test";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { MockWorld, type Fixture } from "../src/admin/mock/world";
import { blankZone, zoneArgs, zoneBoxOf, zoneShapeForm, zoneShapesOf, zoneSizeText, zoneSummary, type ZoneForm, type ZoneRow } from "../src/admin/zones";
import { boxArea, boxFromRadius, boxShort, boxText, dragGrip, gripAt, heightToSlider, okSize, planBox, planScale, sliderToHeight, snapSide, HEIGHT_PRESETS, SIDE_MAX } from "../src/admin/map/zonebox";

const SHAPES = ["sphere", "box"];
const at = (o: Partial<ZoneForm>): ZoneForm => ({ ...blankZone(), name: "Wall", x: "10", y: "20", z: "30", radius: "40", ...o });
const row = (o: Partial<ZoneRow>): ZoneRow => ({ name: "Wall", id: 1, active: true, pos: { x: 10, y: 20, z: 30 }, radius: 40, deny: ["build"], owners: [], allowAdmins: true, ...o });

// ---------------------------------------------------------------- the form's payload

test("a box sends its shape and size and no radius (Kiln.Admin refuses a radius on a new box)", () => {
  const r = zoneArgs(at({ shape: "box", size: { x: 24, y: 30, z: 40 } }), true, [], SHAPES);
  expect(r.error).toBeUndefined();
  expect(r.args).toMatchObject({ x: 10, y: 20, z: 30, shape: "box", size: { x: 24, y: 30, z: 40 } });
  expect("radius" in r.args!).toBe(false);
});

test("a sphere sends its radius; a box turned back into a sphere also says shape sphere", () => {
  const back = zoneArgs(at({ shape: "sphere", size: { x: 24, y: 30, z: 40 }, editing: true }), true, [], SHAPES).args!;
  expect(back).toMatchObject({ radius: 40, shape: "sphere" });
  expect("size" in back).toBe(false);
  // a new sphere (even one switched to a box and back before it was added) sends what a sphere always sent
  for (const f of [at({}), at({ shape: "sphere", size: { x: 24, y: 30, z: 40 } })]) {
    const r = zoneArgs(f, true, [], SHAPES).args!;
    expect(r).toMatchObject({ radius: 40 });
    expect("shape" in r || "size" in r).toBe(false);
  }
  // an older server (no zoneShapes): no shape key at all, as before
  const old = zoneArgs(at({}), true, [], []).args!;
  expect("shape" in old || "size" in old).toBe(false);
});

test("a box's sides are 1 to 4000 m each", () => {
  for (const size of [{ x: 0, y: 10, z: 10 }, { x: 10, y: 4001, z: 10 }, { x: 10, y: 10, z: Number.NaN }])
    expect(zoneArgs(at({ shape: "box", size }), true, [], SHAPES).error).toBe("A box's sides: 1 to 4000 m each.");
  expect(zoneArgs(at({ shape: "box", size: { x: 1, y: 4000, z: 1 } }), true, [], SHAPES).error).toBeUndefined();
  expect(zoneArgs(at({ shape: "box", size: null }), true, [], SHAPES).error).toBe("A box's sides: 1 to 4000 m each.");
});

test("a box on a server without box zones: a new one is refused here, a changed one keeps its size (no radius sent)", () => {
  expect(zoneArgs(at({ shape: "box", size: { x: 24, y: 30, z: 40 } }), true, [], []).error).toBe("Box zones need Kiln 0.2.0-dev.32.3 on the server.");
  // the Kiln Launcher's page (no box editor) saving a box: centre and the rest, its shape and size kept by Kiln.Admin
  const kept = zoneArgs(at({ shape: "box", size: { x: 24, y: 30, z: 40 }, editing: true }), false, [], SHAPES).args!;
  expect(Object.keys(kept).sort()).toEqual(["allowAdmins", "deny", "name", "owners", "x", "y", "z"]);
});

test("a box listed without sides (a base's on a Kiln.Admin older than 0.2.0-dev.32.3) opens as a sphere and saves with its radius", () => {
  // zones_list on 0.2.0-dev.31.33 to 32.2: a base zone is shape "box" with min/max and no size
  const oldBase = row({ base: "6f1c2a90-0000-4000-8000-000000000001", shape: "box", min: { x: 0, y: 0, z: 0 }, max: { x: 64, y: 40, z: 32 } });
  expect(zoneShapeForm(oldBase)).toEqual({ shape: "sphere", size: null });
  // a 0.2.0-dev.32.3 list: a box, its sides brought into 1 to 4000 m each (a base's box may be outside that range)
  expect(zoneShapeForm(row({ base: "b", shape: "box", size: { x: 5000, y: 0.5, z: 30 } }))).toEqual({ shape: "box", size: { x: 4000, y: 1, z: 30 } });
  expect(zoneShapeForm(row({ shape: "box", size: { x: 24, y: 30, z: 40 } }))).toEqual({ shape: "box", size: { x: 24, y: 30, z: 40 } });
  expect(zoneShapeForm(row({ shape: "sphere", size: null }))).toEqual({ shape: "sphere", size: null });
  // leaving its base there: a sphere with the radius the form shows (0.2.0-dev.31.35 refuses it without a radius; 32.1
  // and 32.2 would keep the old reach and drop the one picked), on Kilnwarden and in the Kiln Launcher alike
  for (const extended of [true, false]) {
    const r = zoneArgs(at({ editing: true, base: null, shape: "box", size: null, radius: "55" }), extended, [], []).args!;
    expect(r).toMatchObject({ x: 10, y: 20, z: 30, radius: 55 });
    expect("shape" in r || "size" in r).toBe(false);
  }
  // a box WITH its sides on Kilnwarden before gameplay_status says "box" (not read yet): kept, still no radius
  const kept = zoneArgs(at({ editing: true, shape: "box", size: { x: 24, y: 30, z: 40 } }), true, [], []).args!;
  expect("radius" in kept || "shape" in kept || "size" in kept).toBe(false);
});

test("a base zone sends neither shape nor size (its shape is its base's box)", () => {
  const r = zoneArgs(at({ base: "6f1c2a90-0000-4000-8000-000000000001", shape: "box", size: { x: 24, y: 30, z: 40 } }), true, [], SHAPES).args!;
  expect("shape" in r || "size" in r || "radius" in r || "x" in r).toBe(false);
  expect(r.base).toBe("6f1c2a90-0000-4000-8000-000000000001");
});

test("gameplay_status says whether boxes are taken", () => {
  expect(zoneShapesOf({ available: true, zoneShapes: ["sphere", "box"] })).toEqual(["sphere", "box"]);
  expect(zoneShapesOf({ available: true })).toEqual([]);
  expect(zoneShapesOf(null)).toEqual([]);
  expect(zoneShapesOf({ available: true, zoneShapes: ["sphere", "box", "cylinder"] })).toEqual(["sphere", "box"]);
});

// ---------------------------------------------------------------- what the rows say

test("a row says its size: a box per side, a sphere its radius, a base zone that it follows its base", () => {
  expect(zoneSizeText(row({ shape: "box", size: { x: 24, y: 30, z: 40 }, min: { x: -2, y: 5, z: 10 }, max: { x: 22, y: 35, z: 50 } }))).toBe("24 × 40 m, 30 m high");
  expect(zoneSizeText(row({ shape: "sphere", size: null }))).toBe("40 m");
  expect(zoneSizeText(row({ base: "b", shape: "box", size: { x: 64, y: 40, z: 64 } }))).toBe("follows a base");
  expect(zoneSummary(row({ shape: "box", size: { x: 24, y: 30, z: 40 } }))).toBe("24 × 40 m, 30 m high · refuses Build");
});

test("the map draws a box zone (its own or a base's) as its box, a sphere as a circle", () => {
  expect(zoneBoxOf(row({ shape: "box", size: { x: 24, y: 30, z: 40 }, min: { x: -2, y: 5, z: 10 }, max: { x: 22, y: 35, z: 50 } }))).toEqual({ min: { x: -2, z: 10 }, max: { x: 22, z: 50 } });
  // a box without corners (an older list): around its centre by its size
  expect(zoneBoxOf(row({ shape: "box", size: { x: 24, y: 30, z: 40 } }))).toEqual({ min: { x: -2, z: 10 }, max: { x: 22, z: 50 } });
  expect(zoneBoxOf(row({ base: "b", shape: "box", min: { x: 0, y: 0, z: 0 }, max: { x: 64, y: 40, z: 32 } }))).toEqual({ min: { x: 0, z: 0 }, max: { x: 64, z: 32 } });
  // a box of its own: centre and size win over corners that disagree (as Kiln.Admin loads it)
  expect(zoneBoxOf(row({ shape: "box", size: { x: 24, y: 30, z: 40 }, min: { x: 500, y: 0, z: 500 }, max: { x: 600, y: 1, z: 600 } }))).toEqual({ min: { x: -2, z: 10 }, max: { x: 22, z: 50 } });
  expect(zoneBoxOf(row({ shape: "sphere" }))).toBeNull();
  expect(zoneBoxOf(row({}))).toBeNull();
});

test("sizes read in words, whole or to a tenth", () => {
  expect(boxText({ x: 24, y: 30, z: 40 })).toBe("24 × 40 m, 30 m high");
  expect(boxText({ x: 24.5, y: 4000, z: 1 })).toBe("24.5 × 1 m, 4000 m high");
  expect(boxShort({ x: 24, y: 30, z: 40 })).toBe("24 × 40 × 30 m");
  expect(boxArea({ x: 24, z: 40 })).toBe(960);
  expect(okSize({ x: 1, y: 2, z: 3 })).toBe(true);
  expect(okSize({ x: 0, y: 2, z: 3 })).toBe(false);
  expect(okSize(null)).toBe(false);
});

// ---------------------------------------------------------------- the handles

const P = { cx: 100, cz: 200, sx: 20, sz: 40 };  // west 90, east 110, south 180, north 220

test("a side dragged moves alone: the opposite side stays, the centre follows, whole metres", () => {
  expect(dragGrip(P, "e", { x: 130.4, z: 0 })).toEqual({ cx: 110, cz: 200, sx: 40, sz: 40 });   // west stays at 90
  expect(dragGrip(P, "w", { x: 69.6, z: 999 })).toEqual({ cx: 90, cz: 200, sx: 40, sz: 40 }); // east stays at 110
  expect(dragGrip(P, "n", { x: 0, z: 250 })).toEqual({ cx: 100, cz: 215, sx: 20, sz: 70 });     // south stays at 180
  expect(dragGrip(P, "s", { x: 0, z: 170 })).toEqual({ cx: 100, cz: 195, sx: 20, sz: 50 });     // north stays at 220
});

test("Alt drags in tenths; a side never turns inside out (1 m at least) nor passes 4000 m", () => {
  expect(dragGrip(P, "e", { x: 112.34, z: 0 }, { free: true })).toEqual({ cx: 90 + 22.3 / 2, cz: 200, sx: 22.3, sz: 40 });
  expect(dragGrip(P, "e", { x: 50, z: 0 }).sx).toBe(1);
  expect(dragGrip(P, "w", { x: -10_000, z: 0 }).sx).toBe(SIDE_MAX);
});

test("a corner moves two sides, the opposite corner stays; Shift keeps it square (the longer side)", () => {
  expect(dragGrip(P, "ne", { x: 120, z: 230 })).toEqual({ cx: 105, cz: 205, sx: 30, sz: 50 });
  expect(dragGrip(P, "sw", { x: 80, z: 170 })).toEqual({ cx: 95, cz: 195, sx: 30, sz: 50 });
  // square: both sides 50 from the north-east corner, which stays at (110, 220)
  expect(dragGrip(P, "sw", { x: 80, z: 170 }, { square: true })).toEqual({ cx: 85, cz: 195, sx: 50, sz: 50 });
  // Shift on a side's grip changes nothing (only corners keep it square)
  expect(dragGrip(P, "e", { x: 130, z: 0 }, { square: true })).toEqual({ cx: 110, cz: 200, sx: 40, sz: 40 });
});

test("the whole box moves by whole metres from where the drag started", () => {
  expect(dragGrip(P, "move", { x: 110.6, z: 190.2 }, { from: { x: 100, z: 200 } })).toEqual({ cx: 111, cz: 190, sx: 20, sz: 40 });
  expect(dragGrip(P, "move", { x: 110.66, z: 200 }, { from: { x: 100, z: 200 }, free: true })).toEqual({ cx: 110.7, cz: 200, sx: 20, sz: 40 });
});

test("grips sit on the sides' middles and the corners", () => {
  expect(gripAt(P, "e")).toEqual({ x: 110, z: 200 });
  expect(gripAt(P, "w")).toEqual({ x: 90, z: 200 });
  expect(gripAt(P, "n")).toEqual({ x: 100, z: 220 });
  expect(gripAt(P, "s")).toEqual({ x: 100, z: 180 });
  expect(gripAt(P, "ne")).toEqual({ x: 110, z: 220 });
  expect(gripAt(P, "sw")).toEqual({ x: 90, z: 180 });
  expect(gripAt(P, "move")).toEqual({ x: 100, z: 200 });
  expect(planBox(P)).toEqual({ min: { x: 90, z: 180 }, max: { x: 110, z: 220 } });
});

test("sides snap to 1 m and stay 1 to 4000; a sphere turns into the box around it", () => {
  expect(snapSide(12.4)).toBe(12);
  expect(snapSide(12.46, true)).toBe(12.5);
  expect(snapSide(0.2)).toBe(1);
  expect(snapSide(1e9)).toBe(4000);
  expect(snapSide(Number.NaN)).toBe(1);
  expect(boxFromRadius(30)).toEqual({ x: 60, y: 60, z: 60 });
  expect(boxFromRadius(2000)).toEqual({ x: 4000, y: 4000, z: 4000 });
});

test("the height slider is a log scale from 1 m to 4000 m, its steps suit the height", () => {
  expect(heightToSlider(1)).toBe(0);
  expect(heightToSlider(4000)).toBe(1000);
  expect(sliderToHeight(0)).toBe(1);
  expect(sliderToHeight(1000)).toBe(4000);
  for (const h of [1, 7, 30, 120, 640, 2500]) expect(Math.abs(sliderToHeight(heightToSlider(h)) - h) / h).toBeLessThan(0.05);
  expect(sliderToHeight(heightToSlider(300)) % 10).toBe(0);
  expect(HEIGHT_PRESETS.map((p) => p.h)).toEqual([10, 30, 100, 4000]);
});

test("the plan view fits any box in its frame", () => {
  expect(planScale(20, 40, 240, 160)).toBeCloseTo((160 * 0.62) / 40);
  expect(planScale(4000, 1, 240, 160) * 4000).toBeLessThanOrEqual(240);
});

// ---------------------------------------------------------------- the browser mock keeps Kiln.Admin's rules

const FIXTURE = JSON.parse(readFileSync(join(import.meta.dir, "..", "src", "admin", "mock", "fixtures", "synthetic.json"), "utf8")) as Fixture;
type Any = any; // eslint-disable-line @typescript-eslint/no-explicit-any
const world = () => new MockWorld(FIXTURE);
const zone = (w: MockWorld, name: string) => (w.run("zones_list", {}) as Any[]).find((z) => z.name.toLowerCase() === name.toLowerCase());

test("mock: gameplay_status lists zoneShapes; a box is listed with its size, corners and floor's half diagonal", () => {
  const w = world();
  expect((w.run("gameplay_status", {}) as Any).zoneShapes).toEqual(["sphere", "box"]);
  w.run("zones_add", { name: "Wall", x: 100, y: 50, z: 200, shape: "box", size: { x: 30, y: 10, z: 40 } });
  expect(zone(w, "Wall")).toMatchObject({ shape: "box", base: null, pos: { x: 100, y: 50, z: 200 }, size: { x: 30, y: 10, z: 40 }, min: { x: 85, y: 45, z: 180 }, max: { x: 115, y: 55, z: 220 }, radius: 25 });
  w.run("zones_add", { name: "Ring", x: 1, y: 2, z: 3, radius: 10 });
  expect(zone(w, "Ring")).toMatchObject({ shape: "sphere", size: null, min: null, max: null });
});

test("mock: shape left out keeps it; size alone resizes; a radius on a box passes only as listed", () => {
  const w = world();
  w.run("zones_add", { name: "Wall", x: 100, y: 50, z: 200, shape: "box", size: { x: 30, y: 10, z: 40 } });
  w.run("zones_add", { name: "Wall", deny: ["build"] });
  expect(zone(w, "Wall")).toMatchObject({ shape: "box", size: { x: 30, y: 10, z: 40 }, deny: ["build"] });
  w.run("zones_add", { name: "Wall", size: { x: 50, y: 10, z: 40 } });
  expect(zone(w, "Wall").size).toEqual({ x: 50, y: 10, z: 40 });
  // an older client saving the box untouched sends the listed radius back: it passes
  w.run("zones_add", { name: "Wall", radius: zone(w, "Wall").radius, x: 101 });
  // exactly the listed radius: even 0.001 m off is refused, and nothing else in that request applies
  expect(() => w.run("zones_add", { name: "Wall", radius: zone(w, "Wall").radius + 0.001, x: 500 })).toThrow("is a box");
  expect(zone(w, "Wall").pos.x).toBe(101);
  expect(zone(w, "Wall")).toMatchObject({ shape: "box", pos: { x: 101 } });
  expect(() => w.run("zones_add", { name: "Wall", radius: 12 })).toThrow("zone 'Wall' is a box (50 x 10 x 40 m)");
  expect(() => w.run("zones_add", { name: "New", x: 0, y: 0, z: 0, radius: 10, shape: "box", size: { x: 5, y: 5, z: 5 } })).toThrow("a box has a size per side, not a radius");
  expect(() => w.run("zones_add", { name: "New", x: 0, y: 0, z: 0, shape: "box" })).toThrow("a box zone needs size");
  expect(() => w.run("zones_add", { name: "New", x: 0, y: 0, z: 0, shape: "box", size: { x: 0, y: 5, z: 5 } })).toThrow("size must be {x, y, z}, each 1 to 4000 metres");
  expect(() => w.run("zones_add", { name: "Ball", x: 0, y: 0, z: 0, radius: 5, size: { x: 5, y: 5, z: 5 } })).toThrow("size is for a box zone");
  // and back to a sphere
  w.run("zones_add", { name: "Wall", shape: "sphere", radius: 20 });
  expect(zone(w, "Wall")).toMatchObject({ shape: "sphere", size: null, radius: 20 });
});

test("mock: a base zone leaving its base keeps its box only when every side is 1 to 4000 m", () => {
  const w = world();
  const put = (name: string, max: number) => { (w as Any).zones.push({ name, id: 7, active: true, pos: { x: 0, y: 0, z: 0 }, radius: 10, deny: ["build"], owners: [], allowAdmins: true, base: "6f1c2a90-0000-4000-8000-0000000000ff", min: { x: 0, y: 0, z: 0 }, max: { x: max, y: 20, z: 30 } }); };
  put("Hall", 40);
  w.run("zones_add", { name: "Hall", base: null, shape: "box" });
  expect(zone(w, "Hall")).toMatchObject({ shape: "box", base: null, size: { x: 40, y: 20, z: 30 } });
  put("Huge", 5000);
  expect(() => w.run("zones_add", { name: "Huge", base: null, shape: "box" })).toThrow("size must be {x, y, z}, each 1 to 4000 metres (send an explicit size when leaving this base)");
  w.run("zones_add", { name: "Huge", base: null, shape: "box", size: { x: 4000, y: 20, z: 30 } });
  expect(zone(w, "Huge").size).toEqual({ x: 4000, y: 20, z: 30 });
});

test("mock: an older Kiln.Admin (zoneShapes null) lists no zoneShapes and takes no box", () => {
  const w = world();
  w.zoneShapes = null;
  expect("zoneShapes" in (w.run("gameplay_status", {}) as Any)).toBe(false);
  w.run("zones_add", { name: "Wall", x: 100, y: 50, z: 200, radius: 15, shape: "box", size: { x: 30, y: 10, z: 40 } });
  expect(zone(w, "Wall")).toMatchObject({ shape: "sphere", radius: 15 });
  expect("size" in zone(w, "Wall")).toBe(false);
});
