// Every request uses mockCommunity, never the live relay or Discord.
import { expect, test, type Page } from "@playwright/test";

type Hooks = { community: { requests: () => string[]; anonReply: (name?: string, text?: string) => void; anonGone: () => void; showReport: (id: string) => void } };
const mock = <T,>(page: Page, f: (h: Hooks) => T) => page.evaluate((src) => (new Function("h", `return (${src})(h)`))((window as unknown as { __kilnMock: Hooks }).__kilnMock), f.toString()) as Promise<T>;
const requests = (page: Page) => mock(page, (h) => h.community.requests());
async function open(page: Page, flags = "", deck = false) {
  // Fail closed if a test ever tries the real report service.
  await page.route(/https?:\/\/(?:frostdev\.io|discord\.com)\//, (route) => { throw new Error(`Unexpected external request: ${route.request().url()}`); });
  await page.goto(`/?mock=1${flags ? `&discord=${flags}` : ""}#/${deck ? "deck/" : ""}community`);
  await page.locator(".k-splash").waitFor({ state: "detached" });
}
async function check(page: Page) {
  await page.getByTestId("kc-send").click();
  await page.locator("#kc-line").fill("The game crashes when I open the map");
  await page.getByTestId("kc-next").click();
  await expect(page.getByTestId("kc-check")).toBeVisible();
}

test("signed out: send, read the team's reply, notification Show, and no back and forth", async ({ page }) => {
  await open(page);
  await check(page);
  await expect(page.locator('input[name="kc-zip"][value="public"]')).toHaveCount(0);
  await expect(page.getByTestId("kc-anon-notify")).toBeChecked();
  await page.getByTestId("kc-send-anon").click();
  await expect(page.getByTestId("kc-sent")).toContainText("without your name");
  await page.getByRole("button", { name: "Show my reports" }).click();
  const row = page.getByTestId("kc-report");
  await expect(row).toContainText("The game crashes when I open the map");
  await expect(row).not.toContainText("KR-H4VW");
  await mock(page, (h) => h.community.anonReply("Rowan", "Turn Night Sky off and try again."));
  await page.getByRole("button", { name: "Show", exact: true }).click();
  await expect(row).toContainText("Turn Night Sky off and try again.");
  await expect(row).toContainText("Rowan");
  await expect(row).toContainText("You can't answer here");
  await expect(row.getByRole("textbox")).toHaveCount(0);
  await expect.poll(() => requests(page)).toContain("reports-anonymous");
  expect(await requests(page)).not.toContain("reports");
});

test("signed in but not a member sends without Discord", async ({ page }) => {
  await open(page, "notmember");
  await check(page);
  await page.getByTestId("kc-send-anon").click();
  await expect(page.getByTestId("kc-sent")).toBeVisible();
  expect((await requests(page)).filter((x) => x === "reports-anonymous")).toHaveLength(1);
});

test("the exact anonymous-off answer is clear, offered once, and remembered", async ({ page }) => {
  await open(page, "anonoff");
  await check(page);
  await page.getByTestId("kc-send-anon").click();
  await expect(page.getByTestId("kc-send-state")).toContainText("Reports without Discord aren't available yet");
  await expect(page.getByTestId("kc-send-state").getByRole("button", { name: "Join the Kiln Discord" })).toBeVisible();
  await expect(page.getByTestId("kc-send-anon")).toHaveCount(0);
  await expect(page.getByTestId("kc-send-signin")).toBeVisible();
  // Working dialogs with footer actions omit the header Close button; Escape keeps the draft.
  await page.keyboard.press("Escape");
  await expect(page.getByRole("dialog")).toHaveCount(0);
  await check(page);
  await expect(page.getByTestId("kc-send-state")).toContainText("Reports without Discord aren't available yet");
  await expect(page.getByTestId("kc-send-anon")).toHaveCount(0);
  expect((await requests(page)).filter((x) => x === "reports-anonymous")).toHaveLength(1);
});

for (const [flag, words] of [["anonlimit", "2 reports were sent from your network"], ["anonall", "Kiln support has taken all the reports without a sign-in"]]) {
  test(`${flag}: uses the anonymous sending limit`, async ({ page }) => {
    await open(page, flag);
    await check(page);
    await page.getByTestId("kc-send-anon").click();
    await expect(page.getByTestId("kc-send-state")).toContainText(words);
    expect((await requests(page)).filter((x) => x === "reports-anonymous")).toHaveLength(1);
  });
}

test("reports refresh once, read replies, switch notifications, remove locally, and delete remotely", async ({ page }) => {
  await open(page, "anon");
  const rows = page.getByTestId("kc-report");
  await expect(rows).toHaveCount(2);
  await expect.poll(async () => (await requests(page)).filter((x) => x === "anonymous-posts").length).toBe(1);
  await rows.nth(1).getByRole("button", { name: "Read the replies" }).click();
  await expect(rows.nth(1)).toContainText("Night Sky 0.4 is out now");
  await expect(rows.nth(1)).toContainText("attachment");
  await rows.first().getByRole("button", { name: /More/ }).click();
  await page.getByRole("menuitem", { name: "Turn notifications off" }).click();
  await rows.first().getByRole("button", { name: /More/ }).click();
  await page.getByRole("menuitem", { name: "Remove from this list" }).click();
  await expect(rows).toHaveCount(1);
  expect(await requests(page)).not.toContain("anonymous-delete");
  await rows.first().getByRole("button", { name: /More/ }).click();
  await page.getByRole("menuitem", { name: "Delete my post" }).click();
  await page.getByRole("dialog").getByRole("textbox").fill("delete");
  await page.getByRole("dialog").getByRole("button", { name: "Delete", exact: true }).click();
  await expect(rows).toHaveCount(0);
  expect(await requests(page)).toContain("anonymous-delete");
});

test("gone reports and off polling keep saved replies readable", async ({ page }) => {
  await open(page, "anon,anonoff");
  await expect(page.getByTestId("kc-reports")).toContainText("Kiln support isn't passing on replies");
  await mock(page, (h) => h.community.anonGone());
  await expect(page.getByTestId("kc-report").first()).toContainText("No longer followed");
  await page.getByTestId("kc-report").nth(1).getByRole("button", { name: "Read the replies" }).click();
  await expect(page.getByTestId("kc-report").nth(1)).toContainText("Night Sky 0.4 is out now");
  expect((await requests(page)).filter((x) => x === "anonymous-posts")).toHaveLength(1);
});

test("the show event opens a report from another page", async ({ page }) => {
  await open(page, "anon");
  await page.getByRole("link", { name: "Logs", exact: true }).click();
  await mock(page, (h) => h.community.showReport("1573990884210000077"));
  await expect(page.getByTestId("kc-report").nth(1)).toContainText("Night Sky 0.4 is out now");
});

test("Deck sends without Discord and reads the report's replies", async ({ page }) => {
  await open(page, "", true);
  await page.locator('[data-deck-id="send"]').click();
  await page.locator('[data-deck-id="kind-crash"]').click();
  await page.locator('[data-deck-id="when-load"]').click();
  await page.getByRole("button", { name: "Send without Discord", exact: true }).click();
  await expect(page.getByTestId("deck-sent")).toContainText("without your name");
  await page.getByRole("button", { name: "Show my reports" }).click();
  await expect(page.getByTestId("deck-report")).toBeVisible();
  await mock(page, (h) => h.community.anonReply("Rowan", "Try again after updating."));
  await expect(page.getByTestId("deck-report")).toContainText("Try again after updating.");
  await expect(page.getByTestId("deck-report")).toContainText("You can't answer here");
});
