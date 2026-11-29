// Settings > Game & Kiln > SteamCMD (0.2.0-dev.31.31; Genshi on Nexus 301): the SteamCMD that installs and updates the
// dedicated servers. The row says what runs now (steamcmd from PATH until a location is saved); Save sends the path to
// the backend, which checks it (an absolute path to SteamCMD or its folder; the mock answers as it does) and keeps the
// program; a refused path says why and nothing changes; Use PATH clears it; search finds the row. A screenshot of the row
// goes to SHOTS_DIR (default .out/launcher/shots; SHOTS=0 skips it).
//   bun x playwright test tests/steamcmd-setting.spec.ts
import { expect, test, type Page } from "@playwright/test";
import { mkdirSync } from "node:fs";
import { join } from "node:path";

const SHOTS = process.env.SHOTS_DIR || join(import.meta.dirname, "..", "..", ".out", "launcher", "shots");

async function open(page: Page, route: string) {
  await page.goto(`/#${route}`);
  await page.locator(".k-splash").waitFor({ state: "detached" });
}
const row = (page: Page) => page.getByTestId("steamcmd-row");
const box = (page: Page) => page.locator("#st-steamcmd");
const toast = (page: Page, text: string) => page.locator(".k-toast").filter({ hasText: text });

async function shot(page: Page, name: string) {
  if (process.env.SHOTS === "0") return;
  mkdirSync(SHOTS, { recursive: true });
  await row(page).scrollIntoViewIfNeeded();
  await page.screenshot({ path: join(SHOTS, `mock-steamcmd-${name}.png`) });
}

test("the SteamCMD row in Game & Kiln: steamcmd from PATH, a saved folder becomes its SteamCMD, Use PATH clears it", async ({ page }) => {
  await open(page, "/settings/game");
  await expect(row(page)).toBeVisible();
  await expect(row(page)).toContainText("SteamCMD");
  await expect(row(page)).toContainText("Installs and updates your dedicated servers. Now: steamcmd from PATH.");
  await expect(row(page).getByRole("button", { name: "Use PATH" })).toBeDisabled();
  await shot(page, "path");
  await box(page).fill("/opt/steam");
  await row(page).getByRole("button", { name: "Save" }).click();
  await expect(toast(page, "SteamCMD location saved.")).toBeVisible();
  await expect(row(page)).toContainText("Now: /opt/steam/steamcmd.sh");
  await expect(box(page)).toHaveValue("/opt/steam/steamcmd.sh");
  await shot(page, "saved");
  await row(page).getByRole("button", { name: "Use PATH" }).click();
  await expect(toast(page, "The launcher uses steamcmd from PATH again.")).toBeVisible();
  await expect(row(page)).toContainText("Now: steamcmd from PATH.");
  await expect(box(page)).toHaveValue("");
});

test("a location that is not SteamCMD is refused with the reason and changes nothing", async ({ page }) => {
  await open(page, "/settings/game");
  await box(page).fill("steamcmd.sh");
  await row(page).getByRole("button", { name: "Save" }).click();
  await expect(toast(page, "steamcmd.sh is not an absolute path")).toBeVisible();
  await expect(row(page)).toContainText("Now: steamcmd from PATH.");
  await box(page).fill("/usr/bin/bash.sh");
  await row(page).getByRole("button", { name: "Save" }).click();
  await expect(toast(page, "bash.sh is not SteamCMD")).toBeVisible();
  await shot(page, "refused");
  await expect(row(page)).toContainText("Now: steamcmd from PATH.");
});

test("search finds the SteamCMD row by its words", async ({ page }) => {
  await open(page, "/settings");
  await page.getByRole("textbox", { name: "Search" }).fill("steamcmd");
  await expect(row(page)).toBeVisible();
  await expect(row(page)).toContainText("SteamCMD");
});
