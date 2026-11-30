// The phone minimum (31.35: every admin table is at least 560 px wide on a phone and scrolls sideways in its own box) and
// its per-table opt-out (.ka-table-fit, dev.32): the combat tally, made to fit a phone with its narrow column set, shows
// all its columns at 390 px; a normal wide table (the Combat page's Deaths) still scrolls in its box.
import { expect, test, type Locator, type Page } from "@playwright/test";
import { kapServer } from "./fixtures/kapServer";

const HARNESS = (hash: string) => `/src/admin/harness/index.html?kap=ws://kap.test/kap#/servers/lab/admin/${hash}`;
const LOAD = { timeout: 30_000 };

test.use({ viewport: { width: 390, height: 844 } });

async function kilnwardenHost(page: Page) {
  await page.addInitScript(() => { (window as unknown as { __kilnHarnessHost: unknown }).__kilnHarnessHost = { kind: "kilnwarden" }; });
}

/** The table's box and what it holds: its width on screen, its content's width, and its column heads' right edges. */
const measure = (table: Locator) => table.evaluate((el) => {
  const box = el.getBoundingClientRect();
  const heads = [...el.querySelectorAll('[role="columnheader"]')].map((h) => h.getBoundingClientRect());
  return { left: box.left, right: box.right, client: el.clientWidth, scroll: el.scrollWidth, heads: heads.map((h) => ({ left: h.left, right: h.right })) };
});

test("a phone: the combat tally shows every column; a wide table still scrolls in its own box", async ({ page }) => {
  await kilnwardenHost(page);
  await kapServer(page);
  await page.goto(HARNESS("combat"));
  await page.getByRole("tab", { name: "Tally" }).click(LOAD);
  const tally = page.getByRole("table", { name: "Combat tally" });
  await expect(tally.getByText("Brannoc")).toBeVisible(LOAD);
  // the narrow column set: Player, Dealt, Kills, Deaths, all inside the table's box and the window
  await expect(tally.getByRole("columnheader")).toHaveCount(4);
  const t = await measure(tally);
  expect(t.scroll, "the tally does not scroll sideways").toBeLessThanOrEqual(t.client + 1);
  expect(t.right).toBeLessThanOrEqual(390);
  for (const h of t.heads) {
    expect(h.left).toBeGreaterThanOrEqual(t.left - 1);
    expect(h.right, "a column head clipped by the table's box").toBeLessThanOrEqual(t.right + 1);
  }
  // the page itself does not scroll sideways either
  expect(await page.evaluate(() => document.documentElement.scrollWidth)).toBeLessThanOrEqual(390);

  // a normal table keeps the 560 px minimum and scrolls in its box
  await page.getByRole("tab", { name: "Tools" }).click();
  const deaths = page.getByRole("table", { name: "Deaths" });
  await expect(deaths).toBeVisible(LOAD);
  const d = await measure(deaths);
  expect(d.right).toBeLessThanOrEqual(390);
  expect(d.scroll, "the Deaths table is wider than its box").toBeGreaterThanOrEqual(560);
  expect(d.scroll).toBeGreaterThan(d.client);
  expect(await deaths.evaluate((el) => getComputedStyle(el).overflowX)).toBe("auto");
});
