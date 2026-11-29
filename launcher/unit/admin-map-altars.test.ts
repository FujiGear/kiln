// The admin map's Flame Altar layer (src/admin/map/altars.ts; 0.2.0-dev.31.32, AlphaNovaLight): altars_list as shapes and
// tooltip lines, the Live tab's one line when the server's Kiln has no altars_list, and a zone radius dragged on the map.
import { expect, test } from "bun:test";
import { ALTARS_KILN, altarShapes, altarsCount, altarsHidden, altarsNote, compareKiln, draggedRadius, type AltarsResult } from "../src/admin/map/altars";

const result: AltarsResult = {
  flameLevel: 4, limit: 6,
  altars: [
    { entity: 1025, id: "a1", base: "b1", name: " Home ", pos: { x: 3801, y: 832.5, z: 1433 }, center: { x: 3800, y: 832, z: 1434 }, half: { x: 60, y: 60, z: 60 }, level: 3, abandoned: false },
    { entity: 1026, id: "a2", base: "b1", pos: { x: 3850, y: 830, z: 1434 }, center: { x: 3850, y: 830, z: 1434 }, half: { x: 80, y: 80, z: 80 }, level: null, abandoned: true },
    { entity: 9, pos: { x: Number.NaN, y: 0, z: 0 }, center: { x: Number.NaN, y: 0, z: 0 }, half: { x: 1, y: 1, z: 1 }, abandoned: false },
  ],
};

test("each altar is its spot, its build zone and its tooltip lines", () => {
  const [home, shed, ...rest] = altarShapes(result);
  expect(rest).toEqual([]);  // a row without a position is left out
  expect(home).toMatchObject({ entity: 1025, x: 3801, z: 1433, cx: 3800, cz: 1434, hx: 60, hz: 60, abandoned: false, title: "Home" });
  expect(home.sub).toBe("Level 3 · 120 × 120 m build zone");
  expect(home.more).toEqual(["X 3801 · Z 1433 · H 833", "One base with 2 altars"]);
  expect(shed.title).toBe("Flame Altar");
  expect(shed.sub).toBe("160 × 160 m build zone");  // levels 4 and 5 share 160 m: no level
  expect(shed.more).toContain("Abandoned");
});

test("the count line names the Flame level's limit when the server reads it", () => {
  expect(altarsCount(result)).toBe("3 Flame Altars · Flame level 4 allows 6");
  expect(altarsCount({ altars: [result.altars[0]] })).toBe("1 Flame Altar");
  expect(altarsCount(null)).toBe("0 Flame Altars");
});

test("without altars_list the layer says why in one line", () => {
  expect(altarsNote({ ready: false, hasOp: false, kiln: "0.2.0-dev.31.31" })).toBeNull();
  expect(altarsNote({ ready: true, hasOp: false, kiln: "0.2.0-dev.31.31" })).toBe(`Flame Altars need Kiln ${ALTARS_KILN} or later on the server (it runs 0.2.0-dev.31.31).`);
  expect(altarsNote({ ready: true, hasOp: false, kiln: null })).toBe(`Flame Altars need Kiln ${ALTARS_KILN} or later on the server.`);
  // a Kiln that has it, but this session doesn't list it: no line, the section goes (altarsHidden)
  expect(altarsNote({ ready: true, hasOp: false, kiln: "0.2.0-dev.31.32" })).toBeNull();
  expect(altarsNote({ ready: true, hasOp: true, kiln: "0.2.0-dev.31.32", error: "kiln.build is unavailable" })).toBe("Flame Altars: kiln.build is unavailable");
  expect(altarsNote({ ready: true, hasOp: true, kiln: "0.2.0-dev.31.32" })).toBeNull();
});

test("a role the host doesn't open altars_list to (a Kilnwarden viewer) sees no Flame Altars section at all", () => {
  expect(altarsHidden({ ready: true, hasOp: false, kiln: "0.2.0-dev.31.32" })).toBe(true);
  expect(altarsHidden({ ready: true, hasOp: false, kiln: "0.2.0-dev.32.1" })).toBe(true);
  // an older Kiln (or one that doesn't say): the section stays, with its one line
  expect(altarsHidden({ ready: true, hasOp: false, kiln: "0.2.0-dev.31.31" })).toBe(false);
  expect(altarsHidden({ ready: true, hasOp: false, kiln: null })).toBe(false);
  expect(altarsHidden({ ready: true, hasOp: false, kiln: "dev build" })).toBe(false);
  expect(altarsHidden({ ready: true, hasOp: true, kiln: "0.2.0-dev.31.32" })).toBe(false);
  expect(altarsHidden({ ready: false, hasOp: false, kiln: "0.2.0-dev.31.32" })).toBe(false);
});

test("Kiln versions in order, a release above its pre-releases", () => {
  expect(compareKiln("0.2.0-dev.31.31", ALTARS_KILN)).toBe(-1);
  expect(compareKiln("0.2.0-dev.31.4", "0.2.0-dev.31.32")).toBe(-1);
  expect(compareKiln("0.2.0-dev.32.1", ALTARS_KILN)).toBe(1);
  expect(compareKiln("0.2.0", ALTARS_KILN)).toBe(1);
  expect(compareKiln(ALTARS_KILN, ALTARS_KILN)).toBe(0);
  expect(compareKiln("dev build", ALTARS_KILN)).toBeNull();
});

test("a dragged radius is whole metres from the centre, within zones_add's range", () => {
  expect(draggedRadius({ x: 0, z: 0 }, { x: 30, z: 40 })).toBe(50);
  expect(draggedRadius({ x: 10, z: 10 }, { x: 10.2, z: 10 })).toBe(1);
  expect(draggedRadius({ x: 0, z: 0 }, { x: 9000, z: 0 })).toBe(2000);
});
