// The browser mock's zones and bases keep Kiln.Admin's contract of 0.2.0-dev.32's next patch (src/admin/mock/world.ts,
// mock/protect.ts; docs/kiln/launcher/admin-protocol.md): zones_add's heal and calm, every key kept when left out on a
// zone that is there, gameplay_status.zoneEffects with calmActive and calmReason, and bases_list's altar lines with pos,
// level and name. The pages are built and tested against this mock before a Kiln.Admin with the fields is there.
import { expect, test } from "bun:test";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { MockWorld, type Fixture } from "../src/admin/mock/world";

const FIXTURE = JSON.parse(readFileSync(join(import.meta.dir, "..", "src", "admin", "mock", "fixtures", "synthetic.json"), "utf8")) as Fixture;
type Any = any; // eslint-disable-line @typescript-eslint/no-explicit-any
const world = () => new MockWorld(FIXTURE);
const zone = (w: MockWorld, name: string) => (w.run("zones_list", {}) as Any[]).find((z) => z.name.toLowerCase() === name.toLowerCase());
const AT = { x: 3000, y: 50, z: 2000, radius: 40 };

test("a preset zone: nothing refused, its PvP meaning, heal and calm, and what the list says of calm", () => {
  const w = world();
  w.run("zones_add", { name: "Haven", ...AT, deny: [], owners: [], allowAdmins: true, kinds: null, base: null, pvp: "safe", heal: 4, calm: true });
  expect(zone(w, "Haven")).toMatchObject({ id: 0, active: true, pos: { x: 3000, y: 50, z: 2000 }, radius: 40, deny: [], owners: [], allowAdmins: true, kinds: null, pvp: "safe", base: null, shape: "sphere", heal: 4, calm: true, calmActive: true, calmReason: null });
  w.run("zones_add", { name: "Ring", ...AT, deny: [], pvp: "arena" });
  expect(zone(w, "Ring")).toMatchObject({ pvp: "arena", heal: null, calm: false, calmActive: false, calmReason: null });
});

test("a zone must do something, and heal is 1 to 25 or null", () => {
  const w = world();
  expect(() => w.run("zones_add", { name: "Nothing", ...AT, deny: [] })).toThrow("a zone refuses at least one action, is a safe or arena zone, heals or is calm");
  for (const heal of [0, 26, "4", true]) expect(() => w.run("zones_add", { name: "Bad", ...AT, heal })).toThrow("heal must be a number from 1 to 25");
  expect(() => w.run("zones_add", { name: "Bad", ...AT, calm: "yes" })).toThrow("calm must be true or false");
  w.run("zones_add", { name: "Spring", ...AT, deny: [], heal: 25 });
  expect(zone(w, "Spring")).toMatchObject({ heal: 25, pvp: null, calm: false });
  w.run("zones_add", { name: "Quiet", ...AT, deny: [], calm: true });
  expect(zone(w, "Quiet")).toMatchObject({ calm: true, heal: null });
});

test("on a zone that is there, every key left out keeps what the zone had; null clears", () => {
  const w = world();
  w.run("zones_add", { name: "Keep", ...AT, deny: ["build", "transfer"], owners: ["76561198000000101"], allowAdmins: false, kinds: ["door"], pvp: "safe", heal: 6, calm: true });
  // only a switch is sent: the rest stays (deny went back to the five defaults, owners to none, allowAdmins to true before)
  w.run("zones_add", { name: "keep", calm: false });  // a zone is found by its name, whatever the case
  expect((w.run("zones_list", {}) as Any[]).filter((z) => z.name.toLowerCase() === "keep").length).toBe(1);
  expect(zone(w, "Keep")).toMatchObject({ pos: { x: 3000, y: 50, z: 2000 }, radius: 40, deny: ["build", "transfer"], owners: ["76561198000000101"], allowAdmins: false, kinds: ["door"], pvp: "safe", heal: 6, calm: false });
  w.run("zones_add", { name: "Keep", radius: 55 });
  expect(zone(w, "Keep")).toMatchObject({ radius: 55, deny: ["build", "transfer"], heal: 6 });
  w.run("zones_add", { name: "Keep", heal: null, pvp: null, kinds: null, owners: null, allowAdmins: null });
  expect(zone(w, "Keep")).toMatchObject({ heal: null, pvp: null, kinds: null, owners: [], allowAdmins: true, deny: ["build", "transfer"] });
  // a new zone still needs its centre and radius, and gets the five default denies
  expect(() => w.run("zones_add", { name: "New", deny: ["build"] })).toThrow("radius must be a number");
  w.run("zones_add", { name: "New", ...AT });
  expect(zone(w, "New").deny).toEqual(["build", "break", "terraform", "interact", "loot"]);
});

test("a zone that follows a base takes the base's box; it needs no centre or radius", () => {
  const w = world();
  const base = (w.run("bases_list", {}) as Any[])[0];
  w.run("zones_add", { name: "Hall zone", base: base.key, deny: [], pvp: "safe" });
  const z = zone(w, "Hall zone");
  expect(z).toMatchObject({ base: base.key, baseFound: true, shape: "box", min: base.min, max: base.max });
  expect(z.pos.x).toBe((base.min.x + base.max.x) / 2);
  expect(() => w.run("zones_add", { name: "Nowhere", base: "6f1c2a90-0000-4000-8000-0000000000ff", deny: ["build"] })).toThrow("no base has the Flame Altar 6f1c2a90-0000-4000-8000-0000000000ff now");
  expect(() => w.run("zones_add", { name: "Nowhere", base: "the hall", deny: ["build"] })).toThrow("base must be a Flame Altar's id");
  // any altar of the base names it
  w.run("zones_add", { name: "Second altar", base: base.altars[1].id, deny: ["build"] });
  expect(zone(w, "Second altar")).toMatchObject({ baseFound: true, min: base.min });
});

test("gameplay_status lists the zone effects, and whether calm works here; a server without them lists none", () => {
  const w = world();
  expect(w.run("gameplay_status", {})).toMatchObject({ available: true, zoneEffects: ["heal", "calm"], calmActive: true, calmReason: null });
  w.calmOff = "combat.shelter is not available";
  expect(w.run("gameplay_status", {})).toMatchObject({ calmActive: false, calmReason: "combat.shelter is not available" });
  w.run("zones_add", { name: "Quiet", ...AT, deny: [], calm: true });
  expect(zone(w, "Quiet")).toMatchObject({ calm: true, calmActive: false, calmReason: "combat.shelter is not available" });
  // an older Kiln.Admin: no zoneEffects, and the keys are not kept
  w.zoneEffects = null;
  expect("zoneEffects" in (w.run("gameplay_status", {}) as object)).toBe(false);
  w.run("zones_add", { name: "Old", ...AT, deny: [], pvp: "safe", heal: 4, calm: true });
  expect("heal" in zone(w, "Old") || "calm" in zone(w, "Old")).toBe(false);
});

test("bases_list's altar lines carry pos, level and name; PvP is off until it is set", () => {
  const w = world();
  const bases = w.run("bases_list", {}) as Any[];
  expect(bases.map((b) => [b.name, b.altars.length])).toEqual([["Brannoc's hall", 2], ["Old camp", 1]]);
  expect(bases[0].altars[0]).toEqual({ entity: 5101, id: "6f1c2a90-0000-4000-8000-000000000001", pos: { x: 4200, y: 60, z: 1800 }, level: 3, name: "Brannoc's hall" });
  expect(bases[0].altars[1]).toEqual({ entity: 5102, id: "6f1c2a90-0000-4000-8000-000000000002", pos: { x: 4700, y: 62, z: 1800 }, level: 2 });
  expect(bases[0]).toMatchObject({ min: { x: 4140, z: 1740 }, max: { x: 4740, z: 1860 } });
  expect(w.run("pvp_get", {})).toMatchObject({ mode: "off", available: true });
  expect(w.run("pvp_set", { mode: "arenas" })).toMatchObject({ mode: "arenas" });
  expect(() => w.run("pvp_set", { mode: "sometimes" })).toThrow("mode must be off, everywhere or arenas");
});
