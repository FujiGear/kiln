// Explicit older build support (0.2.0-dev.32.17, `?modage`): a warning only, with no date-only false positives.
import { expect, test, type Page } from "@playwright/test";

async function open(page: Page, query: string) {
  await page.goto(`/${query}#/`);
  await page.locator(".k-splash").waitFor({ state: "detached" });
}
const list = (page: Page) => page.locator(".k-hero").getByRole("list", { name: "Mods" });
const row = (page: Page, name: string, found = false) => list(page).getByRole("listitem")
  .filter(found ? { has: page.getByText(name, { exact: true }), hasText: "Game folder" } : { has: page.getByText(name, { exact: true }), hasNot: page.locator(".k-mod-where") });

test("only explicit older build support warns, with a non-blocking row note and hover", async ({ page }) => {
  await open(page, "?modage");
  const fps = row(page, "FPS Unlock");
  await expect(fps).toBeVisible({ timeout: 10_000 });
  const note = fps.getByText("Built before the game update", { exact: true });
  await expect(note).toBeVisible();
  await expect(note).toHaveClass(/k-tone-warn/);
  await expect(note).toHaveAttribute("title",
    "Built before the current game update. It may not work until its author updates it. It was made for older game versions. Game build: 2 Dec 2026 (build 27093864).");
  await expect(fps.getByRole("switch")).toBeEnabled();
  // Old portable artifacts are not evidence that an author needs to update a mod.
  for (const name of ["Night Sky", "Zoom Out", "Weather Plus"]) {
    await expect(row(page, name).getByText(/before the game update/)).toHaveCount(0);
  }
  await expect(row(page, "Better Map", true).getByText(/before the game update/)).toHaveCount(0);
});

test("without mods made before the update, no row says it", async ({ page }) => {
  await open(page, "");
  await expect(row(page, "Night Sky")).toBeVisible({ timeout: 10_000 });
  await expect(list(page).getByText(/before the game update/)).toHaveCount(0);
});
