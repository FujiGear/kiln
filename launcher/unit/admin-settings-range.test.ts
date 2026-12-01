// The admin pages' live world settings (src/admin/gameSettings.ts, pages/AdminWorldPage.tsx) keep an operator inside the game's own
// range (owner 2026-11-27: "no limits for mods" is a mod's Settings.Set only; Kiln.Admin's settings_set refuses outside Min..Max):
// the sliders follow the range the server reports (settings_get `ranges`, Kiln.Admin since 0.2.0-dev.32), and without one the
// table holds the game's own ranges, never the server readme's wider ones (enemyDamageFactor 5 where the game keeps 2.5).
import { expect, test } from "bun:test";
import { GAME_SETTINGS, NS_PER_MIN, checkSetting, settingsOnServer, withRange, type SettingSpec } from "../src/admin/gameSettings";
import fixture from "../src/admin/mock/fixtures/synthetic.json";
import { MockWorld, OpError, type Fixture } from "../src/admin/mock/world";

const spec = (key: string): SettingSpec => GAME_SETTINGS.find((s) => s.key === key)!;
const game = (fixture as unknown as Fixture).results.settings_get.ranges as Record<string, { min: number; max: number }>;

test("without a reported range the table holds the game's own ranges", () => {
  expect([spec("enemyDamageFactor").min, spec("enemyDamageFactor").max]).toEqual([0.25, 2.5]);
  expect([spec("bossHealthFactor").min, spec("bossHealthFactor").max]).toEqual([0.2, 4]);
  expect([spec("playerDivingTimeFactor").min, spec("playerDivingTimeFactor").max]).toEqual([0.75, 2]);
  expect([spec("flameLevelFogRemoval").min, spec("flameLevelFogRemoval").max]).toEqual([1, 11]);
  // every numeric row of the table is inside the game's range the synthetic server reports (the fixture is the game's)
  for (const s of GAME_SETTINGS.filter((x) => x.kind !== "bool" && x.kind !== "enum")) {
    const r = game[s.key];
    expect(r).toBeDefined();
    const unit = s.kind === "minutes" ? NS_PER_MIN : 1;
    expect(s.min! * unit).toBeGreaterThanOrEqual(r.min - 1e-6);
    expect(s.max! * unit).toBeLessThanOrEqual(r.max + 1e-6);
  }
});

test("a reported range decides the slider and the check", () => {
  // another mod raised difficulty.enemyDamageFactor.max to 10: the game's range, so the operator may go there
  const raised = withRange(spec("enemyDamageFactor"), { min: 0.25, max: 10 });
  expect([raised.min, raised.max]).toEqual([0.25, 10]);
  expect(checkSetting(raised, 8).value).toBe(8);
  expect(checkSetting(spec("enemyDamageFactor"), 4).error).toContain("2.5");
  // the game's float32 bounds read as the operator would type them
  const boss = withRange(spec("bossDamageFactor"), { min: 0.2000000029802322, max: 5 });
  expect([boss.min, boss.max]).toEqual([0.2, 5]);
  expect(checkSetting(boss, 0.2).value).toBe(0.2);
  // minutes and whole numbers rounded inwards: every value the slider offers is inside the range
  const day = withRange(spec("dayTimeDuration"), { min: 90e9, max: 30.5 * NS_PER_MIN });
  expect([day.min, day.max]).toEqual([2, 30]);
  expect(checkSetting(day, 31 * NS_PER_MIN).error).toBeDefined();
  const fog = withRange(spec("flameLevelFogRemoval"), { min: 1, max: 11 });
  expect([fog.min, fog.max]).toEqual([1, 11]);
  // a range that cannot be used leaves the table's
  expect(withRange(spec("enemyDamageFactor"), { min: 3, max: 2 })).toEqual(spec("enemyDamageFactor"));
  expect(withRange(spec("enemyDamageFactor"), undefined)).toEqual(spec("enemyDamageFactor"));
  expect(withRange(spec("enableDurability"), { min: 0, max: 1 })).toEqual(spec("enableDurability"));
});

test("the mock server reports the game's ranges and refuses an operator's value outside them, as Kiln.Admin does", () => {
  const world = new MockWorld(fixture as unknown as Fixture);
  const got = world.run("settings_get", { op: "settings_get" }) as { ranges?: Record<string, { min: number; max: number }> };
  expect(got.ranges?.enemyDamageFactor).toEqual({ min: 0.25, max: 2.5 });
  expect(() => world.run("settings_set", { op: "settings_set", path: "enemyDamageFactor", value: 4 })).toThrow(OpError);
  expect(() => world.run("settings_set", { op: "settings_set", path: "enemyDamageFactor", value: 4 })).toThrow(/allowed 0\.25 to 2\.5/);
  expect(world.run("settings_set", { op: "settings_set", path: "enemyDamageFactor", value: 2.5 })).toMatchObject({ after: 2.5 });
  expect(() => world.run("settings_set", { op: "settings_set", path: "dayTimeDuration", value: 90 * NS_PER_MIN })).toThrow(/allowed 2 min to 60 min/);
  const one = world.run("settings_get", { op: "settings_get", paths: ["enemyDamageFactor"] }) as { ranges?: Record<string, unknown> };
  expect(Object.keys(one.ranges ?? {})).toEqual(["enemyDamageFactor"]);
});

test("a setting the server's game build does not have is left out, not shown as 'not reported'", () => {
  // server 27054986 removed GameSettings.fishingDifficulty: kiln.settings (and Kiln.Admin's settings_get) report every other
  // setting and not that one
  const values: Record<string, unknown> = Object.fromEntries(GAME_SETTINGS.filter((s) => s.key !== "fishingDifficulty").map((s) => [s.key, 1]));
  const shown = settingsOnServer(GAME_SETTINGS, values);
  expect(shown.map((s) => s.key)).not.toContain("fishingDifficulty");
  expect(shown.length).toBe(GAME_SETTINGS.length - 1);
  // a build that has it (26430253) shows it
  expect(settingsOnServer(GAME_SETTINGS, { ...values, fishingDifficulty: "Normal" }).length).toBe(GAME_SETTINGS.length);
  // nothing reported yet (or an older Kiln.Admin): every row stays, each one 'not reported'
  expect(settingsOnServer(GAME_SETTINGS, undefined).length).toBe(GAME_SETTINGS.length);
  expect(settingsOnServer(GAME_SETTINGS, {}).length).toBe(GAME_SETTINGS.length);
});
