// Settings > General > Tray and notifications (0.2.0-dev.32.9; owner 12-01: a hidden launcher can still offer updates):
// "Keep running in the tray when closed" (off by default: closing has always quit the launcher) and "Desktop
// notifications" (on by default), saved at once; a system without a tray (the mock's `?tray=`) or in Steam Deck Game Mode
// says why on the row and its switch is off; search finds both rows. Then the notifications themselves in the mock: a
// launcher out of sight (`?trayAway`) gets one for the mods that did not start, once, and a click opens Play.
// A screenshot of the group goes to SHOTS_DIR (default /mnt/Dongus/kiln-wave/dev32/out/launcher-tray when it exists, else
// .out/launcher/shots; SHOTS=0 skips it).
//   bun x playwright test tests/tray-settings.spec.ts
import { expect, test, type Page } from "@playwright/test";
import { existsSync, mkdirSync } from "node:fs";
import { join } from "node:path";

const LANE_OUT = "/mnt/Dongus/kiln-wave/dev32/out/launcher-tray";
const SHOTS = process.env.SHOTS_DIR || (existsSync(LANE_OUT) ? LANE_OUT : join(import.meta.dirname, "..", "..", ".out", "launcher", "shots"));

async function open(page: Page, query: string, route: string) {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.goto(`/${query}#${route}`);
  await page.locator(".k-splash").waitFor({ state: "detached" });
}
const group = (page: Page) => page.getByTestId("tray-group");
const keep = (page: Page) => page.locator("#st-tray");
const notify = (page: Page) => page.locator("#st-notify");
const saved = (page: Page) => page.evaluate(() => (window as unknown as { __kilnMock: { calls: () => string[] } }).__kilnMock.calls().filter((c) => c === "app_settings_set").length);

async function shot(page: Page, name: string) {
  if (process.env.SHOTS === "0") return;
  mkdirSync(SHOTS, { recursive: true });
  await group(page).scrollIntoViewIfNeeded();
  await page.screenshot({ path: join(SHOTS, `${name}.png`) });
  await group(page).screenshot({ path: join(SHOTS, `${name}-group.png`) });
}

test("the tray switch starts off, notifications on, and each saves at once", async ({ page }) => {
  await open(page, "?mock=1", "/settings/general");
  await expect(group(page)).toBeVisible();
  await expect(group(page)).toContainText("Tray and notifications");
  await expect(page.getByTestId("tray-row")).toContainText("Keep running in the tray when closed");
  await expect(page.getByTestId("tray-row")).toContainText("Closing the window hides Kiln in the tray. Quit from its icon.");
  await expect(page.getByTestId("notify-row")).toContainText("Desktop notifications");
  await expect(page.getByTestId("notify-row")).toContainText("Only while Kiln is hidden, minimized or behind the game.");
  await expect(keep(page)).not.toBeChecked();
  await expect(notify(page)).toBeChecked();
  await expect(keep(page)).toBeEnabled();
  await shot(page, "settings-tray-default");

  const before = await saved(page);
  await page.getByTestId("tray-row").locator("label.k-toggle").click();
  await expect(keep(page)).toBeChecked();
  await expect.poll(() => saved(page)).toBe(before + 1);
  await page.getByTestId("notify-row").locator("label.k-toggle").click();
  await expect(notify(page)).not.toBeChecked();
  await expect.poll(() => saved(page)).toBe(before + 2);
  // More says what stays running and what a notification is for
  await page.getByTestId("tray-row").getByRole("button", { name: "More" }).click();
  await expect(page.getByTestId("tray-row")).toContainText("Starting Kiln again brings the window back.");
  await shot(page, "settings-tray-on");
  // kept: the settings read back say the same (another section and back reads them from the cache the save filled)
  await page.locator('[data-section="advanced"]').first().click();
  await expect(group(page)).toHaveCount(0);
  await page.locator('[data-section="general"]').first().click();
  await expect(keep(page)).toBeChecked();
  await expect(notify(page)).not.toBeChecked();
});

test("a desktop without a tray says why and the switch stays off; notifications still work there", async ({ page }) => {
  await open(page, "?mock=1&tray=noHost", "/settings/general");
  await expect(keep(page)).toBeDisabled();
  await expect(keep(page)).not.toBeChecked();
  await expect(page.getByTestId("tray-row")).toContainText("Your desktop shows no tray icons. On GNOME, turn on the AppIndicator extension.");
  await expect(notify(page)).toBeEnabled();
  await expect(notify(page)).toBeChecked();
  await shot(page, "settings-tray-nohost");
});

test("Steam Deck Game Mode: no tray, no notifications, said quietly on the rows", async ({ page }) => {
  await open(page, "?mock=1&tray=gamescope", "/settings/general");
  await expect(keep(page)).toBeDisabled();
  await expect(notify(page)).toBeDisabled();
  await expect(notify(page)).not.toBeChecked();
  await expect(page.getByTestId("tray-row")).toContainText("Not in Steam Deck Game Mode.");
  await expect(page.getByTestId("notify-row")).toContainText("Not in Steam Deck Game Mode.");
});

test("search finds the tray and the notifications", async ({ page }) => {
  await open(page, "?mock=1", "/settings");
  const search = page.getByRole("textbox", { name: "Search" });
  await search.fill("tray");
  await expect(page.getByTestId("tray-row")).toBeVisible();
  await search.fill("notifications");
  await expect(page.getByTestId("notify-row")).toBeVisible();
});

test("out of sight: one notification for the mods that did not start, once; its click opens Play", async ({ page }) => {
  await open(page, "?mock=1&modsFailed&trayAway", "/settings/general");
  type Hooks = { __kilnMock: { tray: { notes: () => { key: string; target: string; title: string; body: string; action: string }[]; menu: () => { texts: { open: string } | null }; click: (k: string, t?: string) => void } } };
  const notes = () => page.evaluate(() => (window as unknown as Hooks).__kilnMock.tray.notes());
  await expect.poll(async () => (await notes()).filter((n) => n.target === "start").length).toBe(1);
  const n = (await notes()).find((x) => x.target === "start")!;
  expect(n.title).toBe("4 mods did not start");
  expect(n.body).toContain("Hollow Halls Progression");
  expect(n.action).toBe("Open Kiln Launcher");
  // the tray menu has the launcher's words
  expect((await page.evaluate(() => (window as unknown as Hooks).__kilnMock.tray.menu())).texts?.open).toBe("Open Kiln Launcher");
  // a click on it: Play, where the strip says which and why
  await page.evaluate(() => (window as unknown as Hooks).__kilnMock.tray.click("open", "start"));
  await expect(page.getByTestId("mod-start-notice")).toBeVisible();
  // never twice for that start
  await page.waitForTimeout(500);
  expect((await notes()).filter((x) => x.target === "start")).toHaveLength(1);
});
