// All on / All off on the main list (HadToRegister 12-01: "All off (35)" wrapped right above "Add mods", one misclick
// switched every mod off, and the Undo came too late, after "All on" had switched on the mods he kept off): the bulk
// switches live only in the list's More menu, the bar's links never wrap one by one (what does not fit goes into the
// menu, Add mods never), the Undo shows at once right under the bar and only there (HadToRegister 12-01: no toast, its
// button beside Undo is "OK"), it waits for the switch's own save, another profile loaded ends it, and the
// profile keeps the set from before each bulk switch, so "Restore the mod set from before …" works after another bulk
// switch and after a restart. HadToRegister 12-02: Check for updates is the last link to go into the menu (at the window's
// smallest width it stays, with Notes and Last adds beside it), and the More button names the bar links in its menu, with
// a dot, and pulses when one newly goes in.
// Browser mock (src/api/mock.ts): "Ember run" loaded, 12 mods on, 15 off.
import { expect, test, type Page } from "@playwright/test";

async function desktop(page: Page, route = "/") {
  await page.goto(`/#${route}`);
  await page.locator(".k-splash").waitFor({ state: "detached" });
}
const api = <T,>(page: Page, fn: string, ...args: unknown[]) =>
  page.evaluate(async ([f, a]) => {
    const m = (await import("/src/api/commands.ts")) as unknown as Record<string, (...x: unknown[]) => Promise<unknown>>;
    return m[f as string](...(a as unknown[]));
  }, [fn, args] as const) as Promise<T>;
type Mods = Record<string, { id: string; enabled: boolean }[]>;
type Prof = { generation: number; mods: Mods; modSets?: { action: string; scope?: string; count?: number; on?: string[]; off?: string[] }[] };
const profile = (page: Page) => api<Prof>(page, "profileGet", "ember-run");
/** Every listed mod that is on, as "<kind>/<id>". */
const onSet = (mods: Mods) => Object.entries(mods).flatMap(([k, l]) => l.filter((m) => m.enabled).map((m) => `${k}/${m.id}`)).sort();
const say = (page: Page) => page.locator(".k-hero .k-hero-say");
const bar = (page: Page) => page.locator(".k-hero .k-mods-bar");
/** The More button's name: plain, or naming the bar links in its menu ("More: Catalog", HadToRegister 12-02). */
const MORE = /^More( list actions$|: )/;
async function more(page: Page) {
  await bar(page).getByRole("button", { name: MORE }).click();
  const menu = page.getByRole("menu");
  await menu.waitFor();
  return menu;
}
const item = async (page: Page, name: string | RegExp) => (await more(page)).getByRole("menuitem", { name });

test("All on and All off are in the More menu only, and the bar's actions stay on one line at any width", async ({ page }) => {
  for (const width of [1360, 900]) {
    await page.setViewportSize({ width, height: 860 });
    await desktop(page);
    await expect(say(page)).toHaveText(/^12 mods on, 15 off\./, { timeout: 10_000 });
    await expect(bar(page).getByRole("button", { name: /^(All|Shown) (on|off)/ })).toHaveCount(0);
    // the actions group: one line (every action at the same height), Add mods and More at its end
    const tops = await page.locator(".k-hero .k-mods-acts > *").evaluateAll((els) => els.map((e) => Math.round(e.getBoundingClientRect().top + e.getBoundingClientRect().height / 2)));
    expect(Math.max(...tops) - Math.min(...tops), `width ${width}: ${tops}`).toBeLessThanOrEqual(3);
    const names = await page.locator(".k-hero .k-mods-acts").evaluate((el) => [...el.children].map((c) => c.textContent || c.querySelector("[aria-label]")?.getAttribute("aria-label")));
    expect(names.slice(-2), `width ${width}`).toEqual(["Add mods", width === 1360 ? "More list actions" : "More: Catalog"]);
    const menu = await more(page);
    await expect(menu.getByRole("menuitem", { name: "All on (11)" })).toBeEnabled();
    await expect(menu.getByRole("menuitem", { name: "All off (11)" })).toBeEnabled();
    // what did not fit on the bar is in the menu, and only then
    const inline = await bar(page).getByRole("link", { name: "Catalog", exact: true }).count();
    await expect(menu.getByRole("menuitem", { name: "Catalog", exact: true })).toHaveCount(inline ? 0 : 1);
    if (width === 1360) expect(inline).toBe(1);
    else expect(inline).toBe(0);
    // the More button's dot: only with a bar link in its menu
    await expect(bar(page).locator(".k-more-dot")).toHaveCount(inline ? 0 : 1);
    await page.keyboard.press("Escape");
  }
  // from the menu, Catalog still goes to the Catalog
  await (await item(page, "Catalog")).click();
  await expect(page).toHaveURL(/#\/catalog/);
});

test("links go into the menu Catalog first and Check for updates last: at 1024 it stays, with Notes and Last adds beside it", async ({ page }) => {
  // HadToRegister 12-02: the window's minimum stays 1024 (Deck-safe); Check for updates is kept longest instead
  // the two buttons that come and go on the bar, both there: Last adds (kept across starts) and Notes, with two digits
  await page.addInitScript(() => localStorage.setItem("kiln.recentAdds", JSON.stringify([
    { when: "2026-12-02T12:00:00Z", heading: "Added Night Sky", summary: { taken: ["Night Sky"], left: [], notes: [] } }])));
  const acts = page.locator(".k-hero .k-mods-acts");
  const shown = () => acts.locator("[data-link]").evaluateAll((els) => els.map((e) => (e as HTMLElement).dataset.link));
  for (const height of [640, 800, 1200]) {
    await page.setViewportSize({ width: 1024, height });
    // a new page each time (the same address again would keep the page, Notes and all)
    await page.goto("about:blank");
    await desktop(page);
    await expect(say(page)).toHaveText(/^12 mods on, 15 off\./, { timeout: 10_000 });
    // Last adds there, no Notes yet: Catalog went first, then Engines
    await expect(acts.getByRole("button", { name: "Last adds" })).toBeVisible();
    expect(await shown(), `1024x${height}`).toEqual(["updates", "order"]);
    await page.evaluate(async () => {
      const games = await (await import("/src/api/commands.ts")).gameList();
      const { useFolderNotes } = await import("/src/shell/notices.ts");
      const notes = { retained: [], keptFiles: Array.from({ length: 12 }, (_, i) => `mods/kept-${i}`), warnings: [], safetyNotes: [], activated: "9999-12-31T00:00:00Z" };
      useFolderNotes.setState({ byGame: Object.fromEntries(games.map((g) => [g.id, notes])) });
    });
    await expect(acts.getByRole("button", { name: "Notes (12)" })).toBeVisible();
    await expect(acts.getByRole("button", { name: "Last adds" })).toBeVisible();
    // the window narrowed to 1024 with both shown (the bar fits itself when its width changes): Load order went too,
    // Check for updates stays
    await page.setViewportSize({ width: 1100, height });
    await page.evaluate(() => new Promise((done) => requestAnimationFrame(() => requestAnimationFrame(done))));
    await page.setViewportSize({ width: 1024, height });
    await expect(acts.getByRole("button", { name: "Check for updates" }), `1024x${height}`).toBeVisible();
    expect(await shown(), `1024x${height}`).toEqual(["updates"]);
    await expect(bar(page).getByRole("button", { name: MORE })).toHaveAttribute("aria-label", "More: Load order, Engines, Catalog");
  }
});

test("the More button names the links in its menu, shows a dot, and pulses only when a link newly goes in", async ({ page }) => {
  // HadToRegister 12-02: a cue on the More button while bar links are in its menu
  const button = bar(page).getByRole("button", { name: MORE });
  const dot = bar(page).locator(".k-more-dot"), pulse = bar(page).locator(".k-more-pulse");
  // Play opened narrow from another page (its list paints before its mods, then Check for updates pushes Catalog in):
  // the dot, no pulse
  await page.setViewportSize({ width: 1024, height: 860 });
  await desktop(page, "/settings");
  await page.getByRole("navigation", { name: "Main" }).getByRole("link", { name: "Play", exact: true }).click();
  await expect(say(page)).toHaveText(/^12 mods on, 15 off\./, { timeout: 10_000 });
  await expect(dot).toHaveCount(1);
  await page.waitForTimeout(300);
  await expect(pulse).toHaveCount(0);
  await page.setViewportSize({ width: 1360, height: 860 });
  await expect(button).toHaveAttribute("aria-label", "More list actions");
  await expect(button).toHaveAttribute("title", "More list actions");
  await expect(dot).toHaveCount(0);
  // narrower: Catalog goes into the menu; the button says so, pulses, then keeps its dot
  await page.setViewportSize({ width: 1024, height: 860 });
  await expect(button).toHaveAttribute("aria-label", "More: Catalog");
  await expect(button).toHaveAttribute("title", "More: Catalog");
  await expect(dot).toHaveCount(1);
  await expect(pulse).toHaveCount(1);
  await expect(pulse).toHaveCount(0, { timeout: 5_000 });
  await expect(dot).toHaveCount(1);
  // a resize that leaves the same links in the menu: no pulse
  await page.setViewportSize({ width: 1040, height: 860 });
  await page.waitForTimeout(300);
  await expect(pulse).toHaveCount(0);
  await expect(button).toHaveAttribute("aria-label", "More: Catalog");
  // wider again: nothing in the menu, nothing extra, no pulse
  await page.setViewportSize({ width: 1360, height: 860 });
  await expect(button).toHaveAttribute("aria-label", "More list actions");
  await expect(dot).toHaveCount(0);
  await expect(pulse).toHaveCount(0);
  // under reduced motion: the dot and the name, no pulse
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.setViewportSize({ width: 1024, height: 860 });
  await expect(button).toHaveAttribute("aria-label", "More: Catalog");
  await expect(dot).toHaveCount(1);
  await page.waitForTimeout(300);
  await expect(pulse).toHaveCount(0);
});

test("reduced motion turned on while the More button pulses ends the pulse: turned off again, nothing plays again", async ({ page }) => {
  // Sol 12-02: the CSS stopped the animation but the pulse stayed on, and came back with motion
  const dot = bar(page).locator(".k-more-dot"), pulse = bar(page).locator(".k-more-pulse");
  await page.setViewportSize({ width: 1360, height: 860 });
  await desktop(page);
  await expect(say(page)).toHaveText(/^12 mods on, 15 off\./, { timeout: 10_000 });
  await page.setViewportSize({ width: 1024, height: 860 });
  await expect(pulse).toHaveCount(1);
  await page.emulateMedia({ reducedMotion: "reduce" });
  await expect(pulse).toHaveCount(0);
  // past the pulse's own time (2 x 0.75 s), then motion back
  await page.waitForTimeout(1800);
  await page.emulateMedia({ reducedMotion: "no-preference" });
  await page.waitForTimeout(400);
  await expect(pulse).toHaveCount(0);
  await expect(dot).toHaveCount(1);
});

test("All off's Undo shows at once under the bar (no toast), waits for the switch's own save, and puts every mod back", async ({ page }) => {
  type Mock = { __kilnMock: { planCommand: (c: string, p: unknown) => void; openGate: (g: string) => void } };
  await desktop(page);
  await expect(say(page)).toHaveText(/^12 mods on, 15 off\./, { timeout: 10_000 });
  const before = await profile(page);
  // the save of All off is held: the Undo is there anyway, and pressing it waits for that save instead of refusing
  await page.evaluate(() => (window as unknown as Mock).__kilnMock.planCommand("profile_save", { gate: "bulk-save" }));
  await (await item(page, "All off (11)")).click();
  const strip = page.locator(".k-hero .k-mods-undo");
  await expect(strip).toContainText("Switched 11 mods off", { timeout: 1_000 });
  // the strip is the one place: no toast says it again or offers another Undo
  await expect(page.locator(".k-toast").filter({ hasText: "Switched 11 mods off" })).toHaveCount(0);
  await strip.getByRole("button", { name: "Undo" }).click();
  // pressed: the strip goes
  await expect(strip).toHaveCount(0);
  await page.evaluate(() => (window as unknown as Mock).__kilnMock.openGate("bulk-save"));
  await expect.poll(async () => onSet((await profile(page)).mods), { timeout: 15_000 }).toEqual(onSet(before.mods));
  await expect(say(page)).toHaveText(/^12 mods on, 15 off\./);
  await expect(page.locator(".k-toast").filter({ hasText: "Can't undo that" })).toHaveCount(0);
  // one save for the switch (with its mod set), one for the Undo
  const after = await profile(page);
  expect(after.generation).toBe(before.generation + 2);
  expect(after.modSets?.map((s) => [s.action, s.scope, s.count])).toEqual([["off", "all", 11]]);
  expect(after.modSets?.[0].on?.slice().sort()).toEqual(onSet(before.mods));
});

test("after All off and then All on, and a restart, the More menu restores the set from before All off", async ({ page }) => {
  await desktop(page);
  await page.evaluate(() => sessionStorage.setItem("kiln.mock.persist", "1"));
  await page.reload();
  await page.locator(".k-splash").waitFor({ state: "detached" });
  await expect(say(page)).toHaveText(/^12 mods on, 15 off\./, { timeout: 10_000 });
  const before = await profile(page);
  const wasOn = onSet(before.mods);
  // HadToRegister's evening: All off by mistake, then All on to get them back (which also switched on what was off)
  await (await item(page, "All off (11)")).click();
  await expect.poll(async () => onSet((await profile(page)).mods)).toEqual([]);
  await (await item(page, /^All on \(\d+\)$/)).click();
  await expect.poll(async () => onSet((await profile(page)).mods).length).toBeGreaterThan(wasOn.length);
  // the launcher closed and opened again
  await page.reload();
  await page.locator(".k-splash").waitFor({ state: "detached" });
  await expect(say(page)).not.toHaveText(/^12 mods on, 15 off\./, { timeout: 10_000 });
  const menu = await more(page);
  const restores = menu.getByRole("menuitem", { name: /^Restore the mod set from before/ });
  await expect(restores).toHaveCount(2);
  // newest first: before All on, then before All off, each with its time
  await expect(restores.nth(0)).toHaveText(/^Restore the mod set from before “All on \(\d+\)” at \d{1,2}:\d{2}/);
  await expect(restores.nth(1)).toHaveText(/^Restore the mod set from before “All off \(11\)” at \d{1,2}:\d{2}/);
  await restores.nth(1).click();
  await expect.poll(async () => onSet((await profile(page)).mods)).toEqual(wasOn);
  await expect(say(page)).toHaveText(/^12 mods on, /);
  // the restore is a bulk switch too: it has its Undo, and its own entry
  const strip = page.locator(".k-hero .k-mods-undo");
  await expect(strip).toContainText(/^Restored the earlier mod set: \d+ switches changed/);
  const sets = (await profile(page)).modSets ?? [];
  expect(sets.map((s) => s.action)).toEqual(["off", "on", "restore"]);
  // the set from before All off is the one now: restoring it again has nothing to change
  const again = (await more(page)).getByRole("menuitem", { name: /^Restore the mod set from before “All off \(11\)”/ });
  await expect(again).toBeDisabled();
  await expect(again).toHaveAttribute("title", "Your mods are on and off as they were then.");
  await page.keyboard.press("Escape");
  // Undo of the restore: back to everything on
  await strip.getByRole("button", { name: "Undo" }).click();
  await expect.poll(async () => onSet((await profile(page)).mods).length).toBeGreaterThan(wasOn.length);
});

test("the Undo under the bar has OK, and loading another profile ends it, even with the first one loaded again", async ({ page }) => {
  await desktop(page);
  await expect(say(page)).toHaveText(/^12 mods on, 15 off\./, { timeout: 10_000 });
  await (await item(page, "All off (11)")).click();
  const strip = page.locator(".k-hero .k-mods-undo");
  await expect(strip.getByRole("button", { name: "Undo" })).toBeVisible();
  await expect(strip.getByRole("button", { name: "OK", exact: true })).toBeVisible();
  await expect(strip.getByRole("button", { name: "Dismiss" })).toHaveCount(0);
  await expect.poll(async () => onSet((await profile(page)).mods)).toEqual([]);
  await expect(say(page)).not.toHaveText(/^12 mods on/);
  const off = await profile(page);
  const offSay = await say(page).textContent();
  // Vanilla plus loaded, then Ember run again, all within the Undo's time
  await page.evaluate(() => { location.hash = "#/settings/mods"; });
  const sec = page.getByRole("region", { name: "Profiles" });
  for (const name of ["Vanilla plus", "Ember run"]) {
    await sec.getByRole("listitem").filter({ hasText: name }).getByRole("button", { name: "Load" }).click();
    await expect(sec.getByRole("listitem").filter({ hasText: name })).toContainText("Loaded", { timeout: 10_000 });
  }
  await page.evaluate(() => { location.hash = "#/"; });
  await expect(say(page)).toHaveText(offSay ?? "", { timeout: 10_000 });
  // the strip, the one place with the Undo, stays gone with Ember run loaded again, and nothing was written
  await expect(strip).toHaveCount(0);
  await expect(page.getByRole("button", { name: "Undo" })).toHaveCount(0);
  expect((await profile(page)).generation).toBe(off.generation);
});

test("the More menu takes the keyboard: the first item that can act gets focus, the arrows move, Escape goes back", async ({ page }) => {
  await desktop(page);
  await expect(say(page)).toHaveText(/^12 mods on, 15 off\./, { timeout: 10_000 });
  const gen = (await profile(page)).generation;
  await (await item(page, /^All on \(\d+\)$/)).click();
  await expect.poll(async () => (await profile(page)).generation).toBe(gen + 1);
  // every mod on: All on (0) is first and disabled, so All off takes the focus
  const trigger = bar(page).getByRole("button", { name: "More list actions" });
  await trigger.focus();
  await page.keyboard.press("Enter");
  const menu = page.getByRole("menu", { name: "More list actions" });
  await expect(menu.getByRole("menuitem", { name: "All on (0)" })).toBeDisabled();
  await expect(menu.getByRole("menuitem", { name: /^All off \(\d+\)$/ })).toBeFocused();
  await page.keyboard.press("ArrowDown");
  await expect(menu.getByRole("menuitem", { name: /^Restore the mod set from before “All on/ })).toBeFocused();
  await page.keyboard.press("ArrowDown");
  await expect(menu.getByRole("menuitem", { name: /^All off \(\d+\)$/ })).toBeFocused();
  await page.keyboard.press("End");
  await expect(menu.getByRole("menuitem", { name: /^Restore the mod set/ })).toBeFocused();
  await page.keyboard.press("Escape");
  await expect(menu).toHaveCount(0);
  await expect(trigger).toBeFocused();
});
