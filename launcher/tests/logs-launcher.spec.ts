// kiln#164: the Logs page has the launcher's own launcher.log (players were asked for it, and it was not there): a
// Launcher tab after Proxy, with the file's lines, and its Open folder shows launcher.log in the launcher's data folder
// (the other tabs open the game's kiln/logs). Browser mock (src/api/mock.ts).
//   bun x playwright test tests/logs-launcher.spec.ts
import { expect, test, type Page } from "@playwright/test";

async function open(page: Page, route = "/", query = "") {
  await page.goto(`/${query}#${route}`);
  await page.locator(".k-splash").waitFor({ state: "detached" });
  if (await page.evaluate((r) => location.hash !== `#${r}`, route)) await page.evaluate((r) => { location.hash = `#${r}`; }, route);
}
const openedPaths = (page: Page) => page.evaluate(() => (window as unknown as { __kilnMock: { openedPaths: () => string[] } }).__kilnMock.openedPaths());

test("the Logs page shows launcher.log on its Launcher tab and opens its own folder", async ({ page }) => {
  await open(page, "/logs");
  const tabs = page.getByRole("tablist", { name: "Log" }).getByRole("tab");
  await expect(tabs).toHaveText(["Kiln", "Game", "Proxy", "Launcher", /^Kiln mods/, "Crashes", "Tick stats", "Engines"]);
  // Kiln's tab first, as before: its Open folder is the game's kiln/logs
  await page.getByRole("button", { name: "Open folder" }).click();
  await expect.poll(() => openedPaths(page)).toEqual(["/home/player/.local/share/Steam/steamapps/common/Enshrouded/kiln/logs"]);

  await page.getByRole("tab", { name: "Launcher" }).click();
  const log = page.getByRole("log", { name: "launcher.log" });
  await expect(log).toContainText("open: the folder /home/player/.local/share/Steam/steamapps/common/Enshrouded/mods/first-person: xdg-open: opened");
  await expect(log).toContainText("update: Kiln Launcher 0.2.0-dev (mock)");
  await expect(page.getByText(/^launcher\.log, /)).toBeVisible();
  await page.getByRole("button", { name: "Open folder" }).click();
  await expect.poll(() => openedPaths(page)).toEqual([
    "/home/player/.local/share/Steam/steamapps/common/Enshrouded/kiln/logs",
    "/home/player/.local/share/kiln/logs/launcher.log",
  ]);
});

test("a server's Logs page keeps its own tabs", async ({ page }) => {
  await open(page, "/servers/lab/logs");
  await expect(page.getByRole("tablist", { name: "Log" }).getByRole("tab")).toHaveText(["Kiln", "Game", "Proxy", /^Kiln mods/]);
});
