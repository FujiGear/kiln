// The phone minimum (31.35: every admin table is at least 560 px wide on a phone and scrolls sideways in its own box) and
// its per-table opt-out (.ka-table-fit, dev.32): the combat tally, made to fit a phone with its narrow column set, shows
// all its columns at 390 px and 360 px, and at 320 px (too narrow for them) it scrolls as one, its rows under their
// heads; a normal wide table (the Combat page's Deaths) still scrolls in its box.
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

test("a 360 px phone fits the tally; a narrower one scrolls it as one, its rows under their heads", async ({ page }) => {
  await page.setViewportSize({ width: 360, height: 700 });
  await kilnwardenHost(page);
  await kapServer(page);
  await page.goto(HARNESS("combat"));
  await page.getByRole("tab", { name: "Tally" }).click(LOAD);
  const tally = page.getByRole("table", { name: "Combat tally" });
  await expect(tally.getByText("Brannoc")).toBeVisible(LOAD);
  const parts = () => tally.evaluate((el) => {
    const head = el.querySelector(".k-table-head") as HTMLElement, body = el.querySelector(".k-table-scroll") as HTMLElement;
    const lastHead = [...head.querySelectorAll('[role="columnheader"]')].pop()!.getBoundingClientRect().right;
    const lastCell = [...body.querySelector('[role="row"]')!.querySelectorAll('[role="cell"]')].pop()!.getBoundingClientRect().right;
    return { client: el.clientWidth, scroll: el.scrollWidth, head: head.getBoundingClientRect().width, headClient: head.clientWidth,
      headScroll: head.scrollWidth, body: body.getBoundingClientRect().width, bodyClient: body.clientWidth, bodyScroll: body.scrollWidth, bodyRight: body.getBoundingClientRect().right, lastHead, lastCell };
  });
  // 360 px (a common phone): the four columns fit its 336 px box, nothing to scroll
  const fits = await parts();
  expect(fits.scroll, "the tally does not scroll sideways at 360 px").toBeLessThanOrEqual(fits.client + 1);
  expect(fits.lastCell).toBeLessThanOrEqual(fits.bodyRight + 1);
  // 320 px: the four columns need more than its 296 px box, so the table scrolls sideways in it
  await page.setViewportSize({ width: 320, height: 700 });
  await expect.poll(() => tally.evaluate((el) => el.clientWidth)).toBeLessThan(300);
  const m = await parts();
  expect(m.scroll, "the tally is wider than its box").toBeGreaterThan(m.client);
  // its head and its rows are one width, and neither scrolls on its own (the rows would slide out from under their heads)
  expect(Math.abs(m.body - m.head), "the head and the rows are one width").toBeLessThanOrEqual(1);
  expect(m.headScroll, "the head's columns fit the head").toBeLessThanOrEqual(m.headClient + 1);
  expect(m.bodyScroll, "the rows do not scroll sideways on their own").toBeLessThanOrEqual(m.bodyClient + 1);
  // scrolled to its end, the last column's cells are under its head and not clipped by the rows' box
  await tally.evaluate((el) => { el.scrollLeft = el.scrollWidth; });
  const end = await parts();
  expect(Math.abs(end.lastCell - end.lastHead), "the last cells line up with their head").toBeLessThanOrEqual(1);
  expect(end.lastCell, "the last cells are inside the rows' box").toBeLessThanOrEqual(end.bodyRight + 1);
});
