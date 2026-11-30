// The admin deck-out (0.2.0-dev.31.33, lane B6) is Kilnwarden only (owner 2026-11-29): the same server, opened in the Kiln
// Launcher (mock mode) and in Kilnwarden's host (the web harness with host.kind "kilnwarden"). The mock Kiln.Admin serves
// server_stats, combat_tally, the "tally" topic and the players' new fields to both on purpose.
import { expect, test, type Page } from "@playwright/test";
import { kapServer } from "./fixtures/kapServer";

const HARNESS = (hash: string) => `/src/admin/harness/index.html?kap=ws://kap.test/kap#/servers/lab/admin/${hash}`;
const LOAD = { timeout: 30_000 };

/** Kilnwarden's host: its kind and a log of two players (the first one is on now). */
async function kilnwardenHost(page: Page, withLog = true) {
  await page.addInitScript(({ withLog }) => {
    const iso = (agoS: number) => new Date(Date.now() - agoS * 1000).toISOString();
    (window as unknown as { __kilnHarnessHost: unknown }).__kilnHarnessHost = {
      kind: "kilnwarden",
      ...(withLog ? {
        usePlayerActivity: () => [
          { steamId: "76561198000000101", name: "Brannoc", online: true, joins: 12, playedSeconds: 36 * 3600, playedDays: 30, sessionSeconds: 5400, firstSeen: iso(20 * 86400), lastSeen: iso(0) },
          { steamId: "76561198000000555", name: "Maren", online: false, joins: 4, playedSeconds: 7200, playedDays: 30, sessionSeconds: null, firstSeen: iso(9 * 86400), lastSeen: iso(2 * 86400) },
        ],
      } : {}),
    };
  }, { withLog });
}

test.describe("the Combat page's Tally", () => {
  test("Kilnwarden has the Tally tab: the table, the live topic, a sort and a reset", async ({ page }) => {
    await kilnwardenHost(page);
    const kap = await kapServer(page);
    await page.goto(HARNESS("combat"));
    await expect(page.getByRole("tab", { name: "Tally" })).toBeVisible(LOAD);
    await page.getByRole("tab", { name: "Tally" }).click();
    const table = page.getByRole("table", { name: "Combat tally" });
    await expect(table.getByText("Brannoc")).toBeVisible(LOAD);
    await expect(table.getByRole("row")).toHaveCount(4);  // the head and three players
    expect(kap.frames.some((f) => f.t === "sub" && f.topic === "tally")).toBe(true);
    // most damage first; a click on a head sorts by it (ascending first)
    await expect(table.getByRole("row").nth(1)).toContainText("Brannoc");
    await table.getByRole("button", { name: "Deaths" }).click();
    await expect(table.getByRole("row").nth(1)).toContainText("Corvin");
    // reset: asks, then sends {reset: true} and shows the empty table
    await page.getByRole("button", { name: "Reset" }).click();
    await page.getByRole("dialog").getByRole("button", { name: "Reset" }).click();
    await expect(page.getByText("Nothing counted yet")).toBeVisible(LOAD);
    expect(kap.frames.filter((f) => f.t === "req" && f.op === "combat_tally").map((f) => f.args)).toContainEqual({ reset: true });
    // the other tab is the page as it was
    await page.getByRole("tab", { name: "Tools" }).click();
    await expect(page.getByRole("heading", { name: "In the world" })).toBeVisible();
  });

  test("the launcher has no Tally tab, though the server serves combat_tally", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/combat");
    await expect(page.getByRole("heading", { name: "In the world" })).toBeVisible(LOAD);
    await expect(page.getByRole("tab", { name: "Tally" })).toHaveCount(0);
    await expect(page.getByRole("tab")).toHaveCount(0);
    await expect(page.getByText("Combat tally")).toHaveCount(0);
  });

  test("a web host that does not say it is Kilnwarden has none either", async ({ page }) => {
    const kap = await kapServer(page);
    await page.goto(HARNESS("combat"));
    await expect(page.getByRole("heading", { name: "In the world" })).toBeVisible(LOAD);
    await expect(page.getByRole("tab", { name: "Tally" })).toHaveCount(0);
    expect(kap.frames.filter((f) => (f.t === "req" && f.op === "combat_tally") || (f.t === "sub" && f.topic === "tally"))).toEqual([]);
  });
});

test.describe("the Players page's session view", () => {
  test("Kilnwarden shows a player's group and rights, team, powers, session time and log; the seen list adds joins and time played", async ({ page }) => {
    await kilnwardenHost(page);
    await kapServer(page);
    await page.goto(HARNESS("players"));
    const brannoc = page.getByRole("row", { name: /Brannoc/ });
    await expect(brannoc).toBeVisible(LOAD);
    const session = page.getByTestId("player-session");
    await expect(session).toContainText("(id 2)");
    await expect(session).toContainText("Kick and ban");
    await expect(session).toContainText("Extend the base");
    await expect(session).toContainText("On for");
    await expect(session).toContainText("1h 30m");
    await expect(session).toContainText("Joins");
    await expect(session).toContainText("12");
    // the second player: a team and powers
    await page.getByRole("row", { name: /Ysolde/ }).click();
    await expect(session).toContainText("Ember Guard");
    await expect(session).toContainText("Leader");
    await expect(session).toContainText("God mode");
    await expect(session).toContainText("Heal aura");
    await expect(page.getByRole("columnheader", { name: "Team" })).toBeVisible();
    // the seen list: the log's offline player is there, with their joins and the time played
    await page.getByRole("radio", { name: /Everyone seen/ }).click();
    const seen = page.getByRole("table", { name: "Known players" });
    await expect(seen.getByText("Maren")).toBeVisible(LOAD);
    await expect(seen.getByRole("row", { name: /Maren/ })).toContainText("2h");
    await expect(seen.getByRole("columnheader", { name: /Joins/ })).toBeVisible();
  });

  test("Kilnwarden without a log still shows the group, rights, team and powers, and no log columns", async ({ page }) => {
    await kilnwardenHost(page, false);
    await kapServer(page);
    await page.goto(HARNESS("players"));
    await expect(page.getByRole("row", { name: /Brannoc/ })).toBeVisible(LOAD);
    await expect(page.getByTestId("player-session")).toContainText("Kick and ban");
    await expect(page.getByTestId("player-session")).not.toContainText("Joins");
  });

  test("the launcher shows none of it", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/players");
    await expect(page.getByRole("row", { name: /Brannoc/ })).toBeVisible(LOAD);
    await expect(page.getByTestId("player-session")).toHaveCount(0);
    await expect(page.getByRole("columnheader", { name: "Team" })).toHaveCount(0);
    await expect(page.getByText("Kick and ban")).toHaveCount(0);
    await expect(page.getByText("Ember Guard")).toHaveCount(0);
  });
});

test.describe("the map's additions", () => {
  const MAP = HARNESS("map");

  test("Kilnwarden: a team's colour on its player's dot, the base's team and protection on its altars, saved places listed and made from a spot's menu", async ({ page }) => {
    await kilnwardenHost(page);
    const kap = await kapServer(page);
    await page.goto(MAP);
    await expect(page.locator(".ka-map.leaflet-container")).toBeVisible(LOAD);
    // the second mock player is in Ember Guard: their dot is drawn in the team's colour
    await expect(page.locator(".ka-player[data-team]")).toHaveCount(1, LOAD);
    await expect(page.locator(".ka-player").first()).toBeVisible();
    // the first base is Ember Guard's and protected: its altars say so (each pin names the base and which altar it is)
    await page.locator(".ka-altar", { hasText: "Brannoc's hall · altar 1 of 2" }).hover();
    await expect(page.locator(".ka-tip", { hasText: "Team: Ember Guard" })).toBeVisible(LOAD);
    await expect(page.locator(".ka-tip", { hasText: "Protected base" })).toBeVisible();
    // the Live tab's places
    const places = page.getByTestId("map-places");
    await expect(places).toContainText("Ember Gate", LOAD);
    expect(kap.frames.some((f) => f.t === "req" && f.op === "places_list")).toBe(true);
    expect(kap.frames.some((f) => f.t === "req" && f.op === "bases_list")).toBe(true);
    // a spot's menu saves a place
    await page.locator(".ka-map.leaflet-container").click({ button: "right", position: { x: 300, y: 300 } });
    await page.getByRole("menuitem", { name: "Save place here…" }).click();
    await page.getByPlaceholder(/name/i).fill("Fishing hole");
    await page.getByRole("button", { name: "Save", exact: true }).click();
    await expect(places).toContainText("Fishing hole", LOAD);
    expect(kap.frames.filter((f) => f.t === "req" && f.op === "places_set").map((f) => (f.args as { name: string }).name)).toEqual(["Fishing hole"]);
  });

  test("the launcher: plain gold dots, no base lines, no places, none of those requests", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/map");
    await expect(page.locator(".ka-map.leaflet-container")).toBeVisible(LOAD);
    await expect(page.locator(".ka-player").first()).toBeVisible(LOAD);
    await expect(page.locator(".ka-player[data-team]")).toHaveCount(0);
    await page.locator(".ka-altar", { hasText: "Brannoc's hall" }).hover();
    await expect(page.locator(".ka-tip", { hasText: "One base with 2 altars" })).toBeVisible(LOAD);
    await expect(page.locator(".ka-tip", { hasText: "Ember Guard" })).toHaveCount(0);
    await expect(page.locator(".ka-tip", { hasText: "Protected base" })).toHaveCount(0);
    await expect(page.getByTestId("map-places")).toHaveCount(0);
  });

  test("a web host that is not Kilnwarden asks for none of it", async ({ page }) => {
    const kap = await kapServer(page);
    await page.goto(MAP);
    await expect(page.locator(".ka-player").first()).toBeVisible(LOAD);
    await expect(page.getByTestId("map-altars")).toBeVisible(LOAD);
    await expect(page.getByTestId("map-places")).toHaveCount(0);
    await expect(page.locator(".ka-player[data-team]")).toHaveCount(0);
    expect(kap.frames.filter((f) => f.t === "req" && ["places_list", "bases_list", "teams_list"].includes(String(f.op)))).toEqual([]);
  });
});

test.describe("lane B5's panels", () => {
  test("Kilnwarden: the Powers panel in a player's session, and the Items page's Edits and Progression", async ({ page }) => {
    await kilnwardenHost(page);
    const kap = await kapServer(page);
    await page.goto(HARNESS("players"));
    const powers = page.getByRole("group", { name: "Powers" });
    await expect(powers).toBeVisible(LOAD);
    await powers.getByRole("switch", { name: /God/ }).click({ force: true });  // the track covers the input; the state follows the server
    await expect.poll(() => kap.frames.filter((f) => f.t === "req" && f.op === "powers_set").map((f) => f.args)).toContainEqual(expect.objectContaining({ god: true }));
    await page.evaluate(() => { location.hash = "#/servers/lab/admin/items"; });
    await page.getByRole("radio", { name: "Progression" }).click();
    await expect(page.getByText("Progression settings")).toBeVisible(LOAD);
    await page.getByRole("radio", { name: "Edits" }).click();
    await expect(page.getByText("Item edits", { exact: true })).toBeVisible();
    expect(kap.frames.some((f) => f.t === "req" && f.op === "item_edits_list")).toBe(true);
    await page.getByRole("radio", { name: "Give and drop" }).click();
    await expect(page.getByLabel("Search items")).toBeVisible();
  });

  test("the launcher has no Powers panel, no Edits or Progression tab, and asks for none of them", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/players");
    await expect(page.getByRole("row", { name: /Brannoc/ })).toBeVisible(LOAD);
    await expect(page.getByRole("group", { name: "Powers" })).toHaveCount(0);
    await page.goto("/#/servers/lab/admin/items");
    await expect(page.getByLabel("Search items")).toBeVisible(LOAD);
    await expect(page.getByRole("radio", { name: "Progression" })).toHaveCount(0);
    await expect(page.getByRole("radio", { name: "Edits" })).toHaveCount(0);
  });

  test("a web host that is not Kilnwarden asks for no powers, item edits or progression", async ({ page }) => {
    const kap = await kapServer(page);
    await page.goto(HARNESS("players"));
    await expect(page.getByRole("row", { name: /Brannoc/ })).toBeVisible(LOAD);
    await page.evaluate(() => { location.hash = "#/servers/lab/admin/items"; });
    await expect(page.getByLabel("Search items")).toBeVisible(LOAD);
    expect(kap.frames.filter((f) => f.t === "req" && ["powers_get", "item_edits_list", "item_edit_fields", "progression_rules_get"].includes(String(f.op)))).toEqual([]);
  });
});
