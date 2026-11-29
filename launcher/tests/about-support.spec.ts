// Smoke (browser mock): About's "Support Kiln" (components/SupportKiln.tsx). One sentence and one button under the
// tagline; the button opens Kiln's Ko-fi page in the browser (app_open_url, the mock keeps the list of opened links).
// Both distributions have it; nothing else in the launcher does: no pop-up, no reminder, no badge on Play or Settings.
// Screenshots go to $SHOTS_DIR, default .out/launcher/shots/ (SHOTS=0 skips).
import { expect, test, type Page } from "@playwright/test";
import { mkdirSync } from "node:fs";
import { join } from "node:path";

const SHOTS = process.env.SHOTS_DIR || join(import.meta.dirname, "..", "..", ".out", "launcher", "shots");
const KOFI = "https://ko-fi.com/frostdev_ops";
const SENTENCE = "Kiln is free and open source. If it helps you, you can support its development on Ko-fi.";

async function open(page: Page, route: string, query = "/") {
  await page.goto(`${query}#${route}`);
  await page.locator(".k-splash").waitFor({ state: "detached" });
}

async function shot(page: Page, name: string) {
  if (process.env.SHOTS === "0") return;
  mkdirSync(SHOTS, { recursive: true });
  await page.waitForTimeout(400);
  await page.screenshot({ path: join(SHOTS, `mock-${name}.png`) });
}

const opened = (page: Page) => page.evaluate(() => (window as unknown as { __kilnMock: { opened: () => string[] } }).__kilnMock.opened());

for (const [name, query] of [["direct build", "/"], ["Nexus build", "/?dist=nexus"]] as const) {
  test(`${name}: About says Kiln is free and open source, and Support Kiln opens the Ko-fi page`, async ({ page }) => {
    await open(page, "/about", query);
    const line = page.getByTestId("support-kiln");
    await expect(line).toBeVisible();
    await expect(line).toContainText(SENTENCE);
    const button = line.getByRole("button", { name: "Support Kiln" });
    await expect(button).toBeVisible();
    await shot(page, name === "direct build" ? "about-support" : "about-support-nexus");
    // the page may keep the mock's list from an earlier route: this click's own link is the one that counts
    const before = await opened(page);
    await button.click();
    await expect.poll(() => opened(page)).toEqual([...before, KOFI]);
  });
}

test("the line sits inside the window at a small size and wraps instead of overflowing", async ({ page }) => {
  await page.setViewportSize({ width: 900, height: 600 });
  await open(page, "/about");
  const box = await page.getByTestId("support-kiln").boundingBox();
  const button = await page.getByTestId("support-kiln-link").boundingBox();
  expect(box && button).toBeTruthy();
  expect(button!.x + button!.width).toBeLessThanOrEqual(900);
  expect(box!.x + box!.width).toBeLessThanOrEqual(900);
  // above the credits card, not over it
  const credits = await page.locator(".k-card", { has: page.getByRole("heading", { name: "Credits" }) }).boundingBox();
  expect(credits).toBeTruthy();
  expect(box!.y + box!.height).toBeLessThanOrEqual(credits!.y);
  await shot(page, "about-support-small");
});

test("nothing else in the launcher asks for support: not Play, Settings or the header", async ({ page }) => {
  for (const route of ["/", "/settings", "/mods/order", "/runtime"]) {
    await open(page, route);
    await expect(page.getByTestId("support-kiln")).toHaveCount(0);
    await expect(page.getByText(/Ko-fi|Support Kiln/)).toHaveCount(0);
  }
});
