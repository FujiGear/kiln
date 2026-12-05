import { expect, test } from "bun:test";
import { readFileSync } from "node:fs";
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
