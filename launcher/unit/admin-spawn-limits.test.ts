import { expect, test } from "bun:test";
import { readFileSync, readdirSync } from "node:fs";
import { LIMITS } from "../src/admin/api/creatures-admin";

const page = readFileSync(new URL("../src/admin/pages/AdminSpawnPage.tsx", import.meta.url), "utf8");

test("Spawn uses the positive Int32 count range shared with the creature admin", () => {
  expect(LIMITS.summonCount.max).toBe(2 ** 31 - 1);
  expect(page).toContain("n > LIMITS.summonCount.max");
  expect(page).toContain("max={LIMITS.summonCount.max}");
  expect(page).not.toContain("n > 20");
});

test("the spread control has no UI-only fifty metre ceiling", () => {
  const spread = page.match(/<Stepper id="spawn-s"[^>]+>/)?.[0];
  expect(spread).toBeDefined();
  expect(spread).not.toMatch(/\bmax=/);
});

const locales = new URL("../src/i18n/", import.meta.url);
for (const file of readdirSync(locales).filter((f) => f.endsWith(".json"))) {
  test(`${file}: spawn counts follow the op and there is no shared alive quota`, () => {
    const { admin } = JSON.parse(readFileSync(new URL(file, locales), "utf8"));
    expect(admin.spawn.countRange).toContain("{max}");
    expect(admin.spawners.sub).toContain("{alive}");
    expect(admin.spawners.sub).not.toContain("{cap}");
    expect(admin.spawners.footHint).toContain("16");
    expect(admin.spawners.footHint).not.toContain("256");
  });
}

test("the catalog's creature_spawn count picker uses the same op range as Summon", () => {
  const catalog = readFileSync(new URL("../src/admin/pages/AdminCreaturesPage.tsx", import.meta.url), "utf8");
  const picker = catalog.match(/<Stepper label=\{t\("admin\.creatures\.count"\)\}[^>]+>/)?.[0];
  expect(picker).toContain("min={LIMITS.summonCount.min} max={LIMITS.summonCount.max}");
});
