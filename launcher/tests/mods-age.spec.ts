// Mods made before the current game update (0.2.0-dev.32.17, browser mock with `?modage`: Night Sky is a Kiln mod with
// its own signatures built 2026-11-28, Zoom Out's DLLs are from 2026-11-20 and the game folder's Better Map from
// 2026-10-02; the game update is 2026-12-02): each row says so in plain words, with the whole sentence on hover. A warning
// only: the switches and the count stay as they are. Without `?modage` no row says it.
import { expect, test, type Page } from "@playwright/test";

async function open(page: Page, query: string) {
  await page.goto(`/${query}#/`);
  await page.locator(".k-splash").waitFor({ state: "detached" });
}
const list = (page: Page) => page.locator(".k-hero").getByRole("list", { name: "Mods" });
const row = (page: Page, name: string, found = false) => list(page).getByRole("listitem")
  .filter(found ? { has: page.getByText(name, { exact: true }), hasText: "Game folder" } : { has: page.getByText(name, { exact: true }), hasNot: page.locator(".k-mod-where") });

test("a mod built before the game update says so on its row, and the hover says why", async ({ page }) => {
  await open(page, "?modage");
  const sky = row(page, "Night Sky");
  await expect(sky).toBeVisible({ timeout: 10_000 });
  const note = sky.getByText("Built before the game update", { exact: true });
  await expect(note).toBeVisible();
  await expect(note).toHaveClass(/k-tone-warn/);
  await expect(note).toHaveAttribute("title",
    "Built before the current game update. It may not work until its author updates it. Built on 28 Nov 2026. Game update: 2 Dec 2026 (build 27093864).");
  // only a date says so for Zoom Out: "likely"
  const zoom = row(page, "Zoom Out").getByText("Likely built before the game update", { exact: true });
  await expect(zoom).toBeVisible();
  await expect(zoom).toHaveAttribute("title", /^Likely built before the current game update\. It may not work until its author updates it\. Its files are from 20 Nov 2026\./);
  // a game-folder mod keeps its state and shows the age beside it
  const map = row(page, "Better Map", true);
  await expect(map.getByText("Likely built before the game update", { exact: true })).toBeVisible();
  await expect(map.locator(".k-mod-note")).toContainText(/Loads from the game folder|Does not load|A copy is in your list/);
  // other mods say nothing of it
  await expect(row(page, "Weather Plus").getByText(/before the game update/)).toHaveCount(0);
});

test("without mods made before the update, no row says it", async ({ page }) => {
  await open(page, "");
  await expect(row(page, "Night Sky")).toBeVisible({ timeout: 10_000 });
  await expect(list(page).getByText(/before the game update/)).toHaveCount(0);
});
