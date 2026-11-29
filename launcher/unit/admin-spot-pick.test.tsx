// "Pick on the map" for coordinates (src/admin/pick/spot.ts): a form asks for a spot, the map dialog answers; without
// a map dialog on the page (a page mounted on its own) the forms offer no such button.   bun test unit/admin-spot-pick.test.tsx
import { afterEach, expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { CoordInputs, coordText } from "../src/admin/common";
import { answerSpot, pickSpot, spotHost, useSpotPick } from "../src/admin/pick/spot";

afterEach(() => useSpotPick.setState({ req: null, hosted: 0 }));

test("a form asks for a spot and gets the one picked; a closed dialog answers nothing", async () => {
  const off = spotHost();
  const asked = pickSpot("Zone centre");
  expect(useSpotPick.getState().req?.title).toBe("Zone centre");
  answerSpot(useSpotPick.getState().req, { x: 12.345, y: 60, z: -7 });
  expect(await asked).toEqual({ x: 12.345, y: 60, z: -7 });
  expect(useSpotPick.getState().req).toBeNull();
  const second = pickSpot("Spawner");
  answerSpot(useSpotPick.getState().req, null);
  expect(await second).toBeNull();
  // a spot the map knows no height for says so (y null): the form keeps its own y or asks for one
  const third = pickSpot("Place");
  answerSpot(useSpotPick.getState().req, { x: 5, y: null, z: 6 });
  expect(await third).toEqual({ x: 5, y: null, z: 6 });
  off();
});

test("one question at a time: a new one closes the one before it unanswered", async () => {
  const off = spotHost();
  const first = pickSpot("A");
  const firstReq = useSpotPick.getState().req;
  const second = pickSpot("B");
  expect(await first).toBeNull();
  // A's pending terrain-height lookup finishes after B opens.
  answerSpot(firstReq, { x: 9, y: 9, z: 9 });
  expect(useSpotPick.getState().req?.title).toBe("B");
  answerSpot(useSpotPick.getState().req, { x: 1, y: 2, z: 3 });
  expect(await second).toEqual({ x: 1, y: 2, z: 3 });
  off();
});

test("no map dialog on the page: asking answers nothing at once, and the hosts are counted", async () => {
  expect(await pickSpot("Nowhere")).toBeNull();
  const a = spotHost(), b = spotHost();
  expect(useSpotPick.getState().hosted).toBe(2);
  a();
  expect(useSpotPick.getState().hosted).toBe(1);
  b();
  expect(useSpotPick.getState().hosted).toBe(0);
});

test("the coordinate boxes stay (the raw way in); the map button is there only with a map dialog", () => {
  const h = renderToStaticMarkup(<CoordInputs value={coordText({ x: 1, y: 2, z: 3 })} onChange={() => {}} idPrefix="at" />);
  expect((h.match(/<input/g) ?? []).length).toBe(3);
  expect(h).toContain('id="at-x"');
  expect(h).not.toContain("Pick on the map");
});
