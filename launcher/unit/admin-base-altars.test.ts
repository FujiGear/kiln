// Each Flame Altar of a base (src/admin/map/altars.ts; 0.2.0-dev.32's next patch, AlphaNovaLight): the Bases page's
// altar lines (bases_list joined to altars_list by entity), the map pins that name their base, the Live tab's altars by
// base and a base's box to show.
import { expect, test } from "bun:test";
import { altarGroups, altarShapes, baseAltarLines, baseBox, baseOverlay, type AltarsResult, type OverlayBase } from "../src/admin/map/altars";

const HALL = "6f1c2a90-0000-4000-8000-000000000001";
const CAMP = "6f1c2a90-0000-4000-8000-000000000003";
const altars: AltarsResult = {
  flameLevel: 4, limit: 6,
  altars: [
    { entity: 5101, id: HALL, base: HALL, name: "Brannoc's hall", pos: { x: 4200, y: 60.4, z: 1800 }, center: { x: 4200, y: 60, z: 1800 }, half: { x: 60, y: 60, z: 60 }, level: 3, abandoned: false },
    { entity: 5102, id: "6f1c2a90-0000-4000-8000-000000000002", base: HALL, pos: { x: 4700, y: 62, z: 1800 }, center: { x: 4700, y: 62, z: 1800 }, half: { x: 40, y: 40, z: 40 }, level: 2, abandoned: false },
    { entity: 5103, id: CAMP, base: CAMP, name: "Old camp", pos: { x: 1500, y: 52, z: 4200 }, center: { x: 1500, y: 52, z: 4200 }, half: { x: 20, y: 20, z: 20 }, level: 1, abandoned: true },
  ],
};
const hall = {
  key: HALL, name: "Brannoc's hall", present: true, team: null, protect: { on: false },
  altars: [{ entity: 5101, id: HALL }, { entity: 5102, id: "6f1c2a90-0000-4000-8000-000000000002" }],
  min: { x: 4140, y: 0, z: 1740 }, max: { x: 4740, y: 120, z: 1860 },
};
const camp = { key: CAMP, name: "Old camp", present: true, team: null, protect: { on: false }, altars: [{ entity: 5103, id: CAMP }] };

test("a base's altar lines come from altars_list by entity: name or Flame Altar n/m, level, position, abandoned", () => {
  const [a, b] = baseAltarLines(hall, altars);
  expect(a).toEqual({ entity: 5101, id: HALL, name: "Brannoc's hall", named: true, level: 3, pos: { x: 4200, y: 60.4, z: 1800 }, abandoned: false });
  expect(b).toMatchObject({ entity: 5102, name: "Flame Altar 2/2", named: false, level: 2, pos: { x: 4700, y: 62, z: 1800 }, abandoned: false });
  // one altar and no name of its own: no "1/1"
  expect(baseAltarLines({ altars: [{ entity: 5102, id: "x" }] }, altars)[0].name).toBe("Flame Altar");
  expect(baseAltarLines(camp, altars)[0]).toMatchObject({ name: "Old camp", level: 1, abandoned: true });
});

test("without altars_list the lines are names only, or what bases_list itself says of each altar", () => {
  for (const none of [null, undefined, { altars: [] }]) {
    const lines = baseAltarLines(hall, none);
    expect(lines.map((l) => l.name)).toEqual(["Flame Altar 1/2", "Flame Altar 2/2"]);
    expect(lines.every((l) => l.pos === null && l.level === null && !l.abandoned)).toBe(true);
  }
  // 0.2.0-dev.32's next patch: bases_list's altar lines carry pos, level and name themselves
  const k4 = { altars: [{ entity: 5101, id: HALL, pos: { x: 1, y: 2, z: 3 }, level: 4, name: " Keep " }, { entity: null, id: "gone", level: null }] };
  const [a, b] = baseAltarLines(k4, null);
  expect(a).toMatchObject({ name: "Keep", named: true, level: 4, pos: { x: 1, y: 2, z: 3 } });
  expect(b).toMatchObject({ entity: null, name: "Flame Altar 2/2", level: null, pos: null });
  // altars_list wins where both have the altar (it is the fresher read, and the only one that knows abandoned)
  expect(baseAltarLines({ altars: [{ entity: 5103, id: CAMP, pos: { x: 9, y: 9, z: 9 }, level: 5, name: "Stale" }] }, altars)[0]).toMatchObject({ name: "Old camp", level: 1, pos: { x: 1500, y: 52, z: 4200 }, abandoned: true });
  // a position that is not one is none
  expect(baseAltarLines({ altars: [{ entity: 1, id: "a", pos: { x: Number.NaN, y: 0, z: 0 } }] }, null)[0].pos).toBeNull();
});

test("a pin names its base where the base has more than one altar", () => {
  const bases: OverlayBase[] = [hall, camp];
  const [a, b, c] = baseOverlay(altarShapes(altars), bases, []);
  // the base is named after its first altar: that pin and the unnamed one both say which altar of the base they are
  expect(a.title).toBe("Brannoc's hall · altar 1 of 2");
  expect(b.title).toBe("Brannoc's hall · altar 2 of 2");
  expect(c.title).toBe("Old camp");  // a base of one altar: its name as it was
  expect([a.base, b.base, c.base]).toEqual([{ key: HALL, index: 1, of: 2 }, { key: HALL, index: 2, of: 2 }, { key: CAMP, index: 1, of: 1 }]);
  // an altar with a name of its own keeps it; the tooltip says which altar of which base it is
  const named = { ...altars, altars: altars.altars.map((x) => (x.entity === 5102 ? { ...x, name: "Smithy" } : x)) };
  const smithy = baseOverlay(altarShapes(named), bases, [])[1];
  expect(smithy.title).toBe("Smithy");
  expect(smithy.more).toContain("Brannoc's hall · altar 2 of 2");
  // a base nobody named: its altars stay "Flame Altar"
  expect(baseOverlay(altarShapes(named), [{ ...hall, name: null }], [])[0].title).toBe("Brannoc's hall");
  expect(baseOverlay(altarShapes(altars), [{ ...hall, name: null }], [])[1].title).toBe("Flame Altar");
});

test("the Live tab lists the altars by base, the altars no listed base has last", () => {
  const shapes = baseOverlay(altarShapes(altars), [hall], []);
  const groups = altarGroups(shapes, [hall]);
  expect(groups.map((g) => [g.key, g.name, g.altars.map((a) => a.entity)])).toEqual([[HALL, "Brannoc's hall", [5101, 5102]], [null, null, [5103]]]);
  expect(groups[0].box).toEqual({ min: { x: 4140, z: 1740 }, max: { x: 4740, z: 1860 } });
  // no base records (the Kiln Launcher, or a role without bases_list): one group of every altar, as before
  expect(altarGroups(altarShapes(altars), null)).toEqual([{ key: null, name: null, box: null, altars: altarShapes(altars) }]);
  expect(altarGroups([], [hall])).toEqual([]);
});

test("a base's box to show: its own, else the box around its altars' build zones", () => {
  const shapes = altarShapes(altars);
  expect(baseBox(hall, shapes)).toEqual({ min: { x: 4140, z: 1740 }, max: { x: 4740, z: 1860 } });
  expect(baseBox({ ...hall, min: undefined, max: undefined }, shapes)).toEqual({ min: { x: 4140, z: 1740 }, max: { x: 4740, z: 1860 } });
  expect(baseBox(camp, shapes)).toEqual({ min: { x: 1480, z: 4180 }, max: { x: 1520, z: 4220 } });
  expect(baseBox({ altars: [{ entity: 1, id: "nowhere" }] }, shapes)).toBeNull();
});
