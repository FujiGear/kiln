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
    await expect(page.getByText("In the world")).toBeVisible();
  });

  test("the launcher has no Tally tab, though the server serves combat_tally", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/combat");
    await expect(page.getByText("In the world")).toBeVisible(LOAD);
    await expect(page.getByRole("tab", { name: "Tally" })).toHaveCount(0);
    await expect(page.getByRole("tab")).toHaveCount(0);
    await expect(page.getByText("Combat tally")).toHaveCount(0);
  });

  test("a web host that does not say it is Kilnwarden has none either", async ({ page }) => {
    const kap = await kapServer(page);
    await page.goto(HARNESS("combat"));
    await expect(page.getByText("In the world")).toBeVisible(LOAD);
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
    await expect(page.getByRole("columnheader", { name: "On for" })).toBeVisible();
    await expect(brannoc).toContainText("1 h 30 min");
    const session = page.getByTestId("player-session");
    await expect(session).toContainText("Group id 2");
    await expect(session).toContainText("Kick and ban");
    await expect(session).toContainText("Extend the base");
    await expect(session).toContainText("On for");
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
    await expect(seen.getByRole("row", { name: /Maren/ })).toContainText("2 h");
    await expect(seen.getByRole("columnheader", { name: /Joins/ })).toBeVisible();
  });

  test("Kilnwarden without a log still shows the group, rights, team and powers, and no log columns", async ({ page }) => {
    await kilnwardenHost(page, false);
    await kapServer(page);
    await page.goto(HARNESS("players"));
    await expect(page.getByRole("row", { name: /Brannoc/ })).toBeVisible(LOAD);
    await expect(page.getByTestId("player-session")).toContainText("Kick and ban");
    await expect(page.getByRole("columnheader", { name: "On for" })).toHaveCount(0);
    await expect(page.getByTestId("player-session")).not.toContainText("Joins");
  });

  test("the launcher shows none of it", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/players");
    await expect(page.getByRole("row", { name: /Brannoc/ })).toBeVisible(LOAD);
    await expect(page.getByTestId("player-session")).toHaveCount(0);
    await expect(page.getByRole("columnheader", { name: "On for" })).toHaveCount(0);
    await expect(page.getByRole("columnheader", { name: "Team" })).toHaveCount(0);
    await expect(page.getByText("Kick and ban")).toHaveCount(0);
    await expect(page.getByText("Ember Guard")).toHaveCount(0);
  });
});
