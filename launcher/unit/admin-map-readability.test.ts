import { describe, expect, test } from "bun:test";
import { DEFAULT_READABILITY, READABILITY_KEY, SIZE_SCALE, loadReadability, markerRadius, saveReadability, type MapReadability } from "../src/admin/map/readability";

function storage(value: string | null = null) {
  const data = new Map<string, string>();
  if (value !== null) data.set(READABILITY_KEY, value);
  return { getItem: (key: string) => data.get(key) ?? null, setItem: (key: string, text: string) => { data.set(key, text); }, data };
}

describe("map readability storage", () => {
  test("no saved setting keeps the original map", () => {
    expect(loadReadability(storage())).toEqual({ labelSize: "m", iconSize: "m", font: "original" });
    expect(SIZE_SCALE.m).toBe(1);
  });
  test("all settings round-trip under one versioned key", () => {
    const s = storage();
    const value: MapReadability = { labelSize: "xl", iconSize: "l", font: "system" };
    saveReadability(value, s);
    expect(loadReadability(s)).toEqual(value);
    expect([...s.data.keys()]).toEqual([READABILITY_KEY]);
    expect(READABILITY_KEY).toEndWith(".v1");
  });
  test("a record that is not an object, or names no known value, gives the defaults", () => {
    for (const raw of ["{", "null", "[]", '["xl","xl","system"]', "1", '"m"', "{}", '{"version":0,"labelSize":2}',
      '{"labelSize":"huge","iconSize":"XL","font":"Comic Sans"}', '{"labelSize":"toString","iconSize":"__proto__","font":"constructor"}']) {
      expect(loadReadability(storage(raw))).toEqual(DEFAULT_READABILITY);
    }
  });
  test("a partial or partly bad record keeps its good settings; each bad or missing one is its default", () => {
    const cases: [string, MapReadability][] = [
      ['{"labelSize":"xl"}', { labelSize: "xl", iconSize: "m", font: "original" }],
      ['{"labelSize":"huge","iconSize":"l","font":"system"}', { labelSize: "m", iconSize: "l", font: "system" }],
      ['{"labelSize":"l","iconSize":null,"font":"system"}', { labelSize: "l", iconSize: "m", font: "system" }],
      ['{"labelSize":"l","iconSize":"l","font":"url(evil)"}', { labelSize: "l", iconSize: "l", font: "original" }],
      ['{"labelSize":"l","iconSize":"l","font":["system"]}', { labelSize: "l", iconSize: "l", font: "original" }],
      // a later version's extra field is ignored, never copied into the settings
      ['{"labelSize":"s","iconSize":"xl","font":"sans","outline":"strong"}', { labelSize: "s", iconSize: "xl", font: "sans" }],
    ];
    for (const [raw, want] of cases) expect(loadReadability(storage(raw))).toEqual(want);
  });
  test("blocked storage never prevents use of the map", () => {
    const blocked = { getItem: () => { throw Error("blocked"); }, setItem: () => { throw Error("quota"); } };
    expect(loadReadability(blocked)).toEqual(DEFAULT_READABILITY);
    expect(() => saveReadability(DEFAULT_READABILITY, blocked)).not.toThrow();
  });
  test("callers cannot mutate the defaults through a loaded value", () => {
    const value = loadReadability(storage());
    value.labelSize = "xl";
    expect(loadReadability(storage()).labelSize).toBe("m");
  });
});

describe("canvas marker drawing and hit radius", () => {
  test("medium preserves the old zoom bounds and finder scales", () => {
    for (const zoom of [0, 1, 3.25, 5, 9, 12]) for (const finder of [0.9, 1, 1.2]) {
      expect(markerRadius(zoom, finder, "m")).toBe(Math.max(12, Math.min(40, 6 + zoom * 5)) * finder / 2);
    }
  });
  test("the same radius used by Leaflet hit-testing grows and shrinks with the drawing", () => {
    const medium = markerRadius(5, 1, "m");
    for (const size of ["s", "m", "l", "xl"] as const) {
      const radius = markerRadius(5, 1, size);
      expect(radius).toBe(medium * SIZE_SCALE[size]);
      expect(radius * 2).toBe(31 * SIZE_SCALE[size]);
    }
    const offset = medium + 3; // outside M's radius + the canvas renderer's 2 px tolerance
    expect(offset > medium + 2).toBe(true);
    expect(offset < markerRadius(5, 1, "l") + 2).toBe(true);
  });
});
