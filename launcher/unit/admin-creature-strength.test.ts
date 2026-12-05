// Creature strength in the admin forms (src/admin/api/creatures-admin.ts), since 0.2.0-dev.32.17: like Kiln.Admin, no
// ends of Kiln's on level, health and damage. Only what means nothing is refused: a level that is not a whole number
// from 1, a factor of 0 or below, not a number.   bun test unit/admin-creature-strength.test.ts
import { expect, test } from "bun:test";
import { LIMITS, factorsProblem, groupProblem, raidProblem, spawnerProblem, type SpawnerInput } from "../src/admin/api/creatures-admin";

import { LIMITS as PROTECT_LIMITS } from "../src/admin/api/protect-admin";

const spawner = (o: Partial<SpawnerInput> = {}): SpawnerInput => ({
  name: "Boss pit", what: "Enemy_Vukah", x: 0, y: 0, z: 0, count: 1, respawnSeconds: 300, radius: 128, enabled: true, ...o,
});

test("boss tiers and tiny creatures are taken: any whole level from 1, any factor above 0", () => {
  expect(LIMITS.level).toEqual({ min: 1 });
  expect("health" in LIMITS).toBe(false);
  expect("damage" in LIMITS).toBe(false);
  for (const o of [{ level: 250, health: 100, damage: 20 }, { level: 1, health: 0.01, damage: 0.001 }, { level: 100000, health: 1e6, damage: 1e4 }, {}])
    expect(factorsProblem(o)).toBeNull();
  expect(spawnerProblem(spawner({ level: 250, health: 100, damage: 20 }))).toBeNull();
  expect(groupProblem({ name: "Boss", lines: [{ what: "Enemy_Vukah", count: 1, level: 300, health: 50, damage: 15, loot: "game" }] })).toBeNull();
});

test("what means nothing is refused, with the field", () => {
  expect(factorsProblem({ level: 0 })).toEqual({ field: "level", min: 1 });
  expect(factorsProblem({ level: 1.5 })).toEqual({ field: "level", min: 1 });
  expect(factorsProblem({ level: Infinity })).toEqual({ field: "level", min: 1 });
  expect(factorsProblem({ health: 0 })).toEqual({ field: "health", above: 0 });
  expect(factorsProblem({ health: -1 })).toEqual({ field: "health", above: 0 });
  expect(factorsProblem({ damage: NaN })).toEqual({ field: "damage", above: 0 });
  expect(factorsProblem({ damage: Infinity })).toEqual({ field: "damage", above: 0 });
  expect(spawnerProblem(spawner({ health: 0 }))).toEqual({ field: "health", above: 0 });
  expect(groupProblem({ name: "G", lines: [{ what: "Enemy_Vukah", count: 1, damage: -2, loot: "game" }] })).toEqual({ field: "damage", above: 0 });
});


test("spawner and raid requests are not restricted to the former framework ranges", () => {
  expect(spawnerProblem(spawner({ count: 51, respawnSeconds: 86401, radius: 513, spread: 65 }))).toBeNull();
  expect(spawnerProblem(spawner({ respawnSeconds: 0, radius: 0 }))).toBeNull();
  expect(groupProblem({ name: "G", lines: Array.from({ length: 17 }, () => ({ what: "Enemy_Vukah", count: 21, loot: "game" })) })).toBeNull();
  expect(raidProblem({ name: "R", group: "G", zone: "Z", everyMinutes: 1, warnSeconds: 301, enabled: true, onlyWhenOccupied: true })).toBeNull();
  expect(raidProblem({ name: "R", group: "G", zone: "Z", everyMinutes: 1441, warnSeconds: 0, enabled: true, onlyWhenOccupied: true })).toBeNull();
  expect(LIMITS.spawners).toBeGreaterThan(64);
  expect(LIMITS.groups).toBeGreaterThan(32);
  expect(LIMITS.raids).toBeGreaterThan(64);
  expect(LIMITS.summonCount.max).toBeGreaterThan(50);
});


test("trusted admin team and object forms have no small count quotas", () => {
  expect(PROTECT_LIMITS.teams).toBeGreaterThan(32);
  expect(PROTECT_LIMITS.objects).toBeGreaterThan(256);
  expect(PROTECT_LIMITS.members).toBe(64); // the existing membership limit is not changed by this test
});
