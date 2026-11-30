// Kilnwarden's zone presets (src/admin/zones.ts; 0.2.0-dev.32's next patch, AlphaNovaLight): a PvP zone and a safe zone
// change nothing else (no denies, no owners), a safe zone may heal and calm where the server lists those effects
// (gameplay_status.zoneEffects), and a zone says what it is in a few words. The Kiln Launcher's form sends none of it.
import { expect, test } from "bun:test";
import { DEFAULT_DENY, SAFE_HEAL, blankZone, presetFields, zoneArgs, zoneCalmNote, zoneKind, zoneLook, zoneSummary, type ZoneForm, type ZoneRow } from "../src/admin/zones";

const at = (o: Partial<ZoneForm>): ZoneForm => ({ ...blankZone(), name: "Ring", x: "10", y: "20", z: "30", radius: "40", ...o });
const BOTH = ["heal", "calm"];
const row = (o: Partial<ZoneRow>): ZoneRow => ({ name: "Ring", id: 0, active: true, pos: { x: 10, y: 20, z: 30 }, radius: 40, deny: [], owners: [], allowAdmins: true, ...o });

test("a PvP zone refuses nothing and has no owners: only its PvP meaning is sent", () => {
  const r = zoneArgs(at(presetFields("pvp", { heal: true, calm: true })), true, BOTH);
  expect(r.error).toBeUndefined();
  expect(r.args).toEqual({ name: "Ring", x: 10, y: 20, z: 30, radius: 40, deny: [], owners: [], allowAdmins: true, kinds: null, pvp: "arena", base: null, heal: null, calm: false });
});

test("a safe zone heals and calms where the server lists the effects, each by its own switch", () => {
  expect(zoneArgs(at(presetFields("safe", { heal: true, calm: true })), true, BOTH).args).toMatchObject({ deny: [], owners: [], allowAdmins: true, kinds: null, base: null, pvp: "safe", heal: SAFE_HEAL, calm: true });
  expect(SAFE_HEAL).toBe(4);
  expect(zoneArgs(at(presetFields("safe", { heal: false, calm: true })), true, BOTH).args).toMatchObject({ pvp: "safe", heal: null, calm: true });
  expect(zoneArgs(at(presetFields("safe", { heal: true, calm: false })), true, BOTH).args).toMatchObject({ pvp: "safe", heal: SAFE_HEAL, calm: false });
});

test("an effect the server does not list is never sent (an older Kiln.Admin keeps its zones as they are)", () => {
  const safe = at(presetFields("safe", { heal: true, calm: true }));
  const none = zoneArgs(safe, true, []).args!;
  expect(none).toMatchObject({ deny: [], pvp: "safe" });
  expect("heal" in none || "calm" in none).toBe(false);
  const heal = zoneArgs(safe, true, ["heal"]).args!;
  expect(heal.heal).toBe(SAFE_HEAL);
  expect("calm" in heal).toBe(false);
});

test("a zone must do something: refuse an action, or be a PvP or safe zone, or heal, or be calm", () => {
  expect(zoneArgs(at({ deny: [] }), true, BOTH).error).toContain("Pick what the zone refuses");
  expect(zoneArgs(at({ deny: [], heal: 6 }), true, BOTH).error).toBeUndefined();
  expect(zoneArgs(at({ deny: [], calm: true }), true, BOTH).error).toBeUndefined();
  expect(zoneArgs(at({ deny: [], pvp: "arena" }), true, []).error).toBeUndefined();
  // an effect the server lacks does nothing: it does not make an empty zone a zone
  expect(zoneArgs(at({ deny: [], heal: 6, calm: true }), true, []).error).toContain("Pick what the zone refuses");
});

test("healing is 1 to 25 percent", () => {
  for (const heal of [0, 26, -1, Number.NaN]) expect(zoneArgs(at({ heal }), true, BOTH).error).toBe("Healing: 1 to 25 % of a player's health every 2 s.");
  for (const heal of [1, 4, 25]) expect(zoneArgs(at({ heal }), true, BOTH).args).toMatchObject({ heal, deny: DEFAULT_DENY });
});

test("the Kiln Launcher's form sends none of Kilnwarden's fields, and still needs a refused action", () => {
  const args = zoneArgs(at({ pvp: "safe", heal: 4, calm: true, kinds: ["door"], base: "b" }), false, BOTH).args!;
  expect(Object.keys(args).sort()).toEqual(["allowAdmins", "deny", "name", "owners", "radius", "x", "y", "z"]);
  expect(zoneArgs(at({ deny: [], pvp: "arena", heal: 4, calm: true }), false, BOTH).error).toContain("Pick what the zone refuses");
});

test("which preset a zone is: exactly a preset's shape, else a custom zone", () => {
  expect(zoneKind(row({ pvp: "arena" }))).toBe("pvp");
  expect(zoneKind(row({ pvp: "safe" }))).toBe("safe");
  expect(zoneKind(row({ pvp: "safe", heal: 10, calm: true }))).toBe("safe");
  // anything a preset would drop when saved makes it custom: a refusal, an owner, admins kept out, kinds, a base
  expect(zoneKind(row({ pvp: "arena", deny: ["build"] }))).toBe("custom");
  expect(zoneKind(row({ pvp: "safe", owners: ["76561198000000101"] }))).toBe("custom");
  expect(zoneKind(row({ pvp: "safe", allowAdmins: false }))).toBe("custom");
  expect(zoneKind(row({ pvp: "arena", kinds: ["door"] }))).toBe("custom");
  expect(zoneKind(row({ pvp: "safe", base: "6f1c" }))).toBe("custom");
  // a PvP zone that heals or calms is no preset; a zone with no PvP meaning neither
  expect(zoneKind(row({ pvp: "arena", heal: 4 }))).toBe("custom");
  expect(zoneKind(row({ pvp: "arena", calm: true }))).toBe("custom");
  expect(zoneKind(row({ deny: ["build"] }))).toBe("custom");
});

test("a zone's colour follows its kind", () => {
  expect(zoneLook(row({ pvp: "arena" }))).toBe("pvp");
  expect(zoneLook(row({ pvp: "safe", deny: ["build"] }))).toBe("safe");
  expect(zoneLook(row({ deny: ["build"] }))).toBe("plain");
  expect(zoneLook(row({ pvp: null }))).toBe("plain");
});

test("the map's popup says what a zone is, then its size and what it refuses", () => {
  expect(zoneSummary(row({ pvp: "arena" }))).toBe("PvP zone · 40 m");
  expect(zoneSummary(row({ pvp: "safe", heal: 4, calm: true, calmActive: true }))).toBe("Safe zone · heals · calm · 40 m");
  expect(zoneSummary(row({ pvp: "safe", heal: 4 }))).toBe("Safe zone · heals · 40 m");
  expect(zoneSummary(row({ deny: ["build", "break"] }))).toBe("40 m · refuses Build, Dismantle");
  expect(zoneSummary(row({ pvp: "arena", deny: ["spawn"] }))).toBe("PvP zone · 40 m · refuses Enemy spawns");
  // nothing refused: no "refuses" with nothing after it
  expect(zoneSummary(row({ pvp: "arena" }))).not.toContain("refuses");
  // a zone that follows a base has no radius of its own to show
  expect(zoneSummary(row({ pvp: "safe", base: "6f1c", radius: 71.3 }))).toBe("Safe zone · follows a base");
  // calm that cannot work here says so
  expect(zoneSummary(row({ pvp: "safe", calm: true, calmActive: false, calmReason: "no combat.shelter" }))).toBe("Safe zone · calm (not working) · 40 m");
});

test("why a calm zone is not calm: the zone's own reason", () => {
  expect(zoneCalmNote(row({ calm: true, calmActive: false, calmReason: "this Kiln has no Combat.Shelter" }))).toBe("Enemies are not kept off here now: this Kiln has no Combat.Shelter");
  expect(zoneCalmNote(row({ calm: true, calmActive: false, calmReason: null }))).toBe("Enemies are not kept off here now.");
  expect(zoneCalmNote(row({ calm: true, calmActive: true }))).toBeNull();
  // calmActive is false on a zone that is not calm: nothing to say
  expect(zoneCalmNote(row({ calm: false, calmActive: false }))).toBeNull();
  // a server that does not say (an older one): nothing to say
  expect(zoneCalmNote(row({ calm: true }))).toBeNull();
});
