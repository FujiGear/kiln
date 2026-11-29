// Kilnwarden's base overlay on the map's altars (src/admin/map/altars.ts baseOverlay): a base's team colour and protection.
import { expect, test } from "bun:test";
import { baseOverlay, type AltarShape, type OverlayBase, type OverlayTeam } from "../src/admin/map/altars";

const shape = (entity: number, more: string[] = ["X 1 · Z 2 · H 3"]): AltarShape => ({ entity, x: 1, z: 2, y: 3, cx: 1, cz: 2, hx: 20, hz: 20, abandoned: false, title: "Altar", sub: "", more });
const teams: OverlayTeam[] = [{ id: "t1", name: "Ember Guard", color: "#e5530a" }, { id: "t2", name: "Bad", color: "orange" }];
const base = (o: Partial<OverlayBase> & { altars: number[] }): OverlayBase => ({ present: true, team: null, protect: { on: false }, ...o, altars: o.altars.map((entity) => ({ entity })) });

test("a base's altars take its team's colour, its protection and the lines for them", () => {
  const [a, b, c] = baseOverlay([shape(1), shape(2), shape(3)], [base({ altars: [1, 2], team: "t1", protect: { on: true } })], teams);
  expect(a).toMatchObject({ color: "#e5530a", guarded: true });
  expect(a.more).toEqual(["X 1 · Z 2 · H 3", "Team: Ember Guard", "Protected base"]);
  expect(b.color).toBe("#e5530a");
  expect(c).toEqual(shape(3));  // an altar without a base record stays as it was
});

test("a base with no team or no protection says only what it has; a colour that is not #rrggbb is not used", () => {
  const [a] = baseOverlay([shape(1)], [base({ altars: [1], protect: { on: true } })], teams);
  expect(a.more).toEqual(["X 1 · Z 2 · H 3", "Protected base"]);
  expect(a.color).toBeUndefined();
  const [b] = baseOverlay([shape(1)], [base({ altars: [1], team: "t2" })], teams);
  expect(b.more).toEqual(["X 1 · Z 2 · H 3", "Team: Bad"]);
  expect(b.color).toBeUndefined();
  expect(b.guarded).toBe(false);
});

test("a base that is not there, no bases and a team the list lacks change nothing", () => {
  const list = [shape(1)];
  expect(baseOverlay(list, [base({ altars: [1], team: "t1", present: false })], teams)).toEqual(list);
  expect(baseOverlay(list, null, teams)).toBe(list);
  expect(baseOverlay(list, [], teams)).toBe(list);
  expect(baseOverlay(list, [base({ altars: [1], team: "gone" })], teams)[0].more).toEqual(["X 1 · Z 2 · H 3"]);
});
