// Browser-only fixtures. No game, server process, or save directories are opened.
import { expect, test, type Page } from "@playwright/test";
import verified from "../unit/fixtures/partial-mode/verified.json" with { type: "json" };
import unverified from "../unit/fixtures/partial-mode/unverified.json" with { type: "json" };
import holds from "../unit/fixtures/partial-mode/holds.json" with { type: "json" };
import missing from "../unit/fixtures/partial-mode/missing.json" with { type: "json" };

async function open(page: Page, target: "client" | "server", fixture: unknown) {
  await page.goto(`/#${target === "client" ? "/" : "/servers/lab/overview"}`);
  await page.locator(".k-splash").waitFor({ state: "detached" });
  await page.waitForFunction(() => !!(window as unknown as { __kilnMock?: unknown }).__kilnMock);
  await page.evaluate(({ fixture, target }) => {
    (window as unknown as { __kilnMock: { setBuildFeatures: (f: unknown, target: string) => void } }).__kilnMock.setBuildFeatures(fixture, target);
  }, { fixture, target });
  const panel = page.getByRole("region", { name: "Build & features", exact: true });
  await expect(panel).toBeVisible({ timeout: 30_000 });
  return panel;
}

for (const target of ["client", "server"] as const) {
  test(`${target}: verified build, zero off`, async ({ page }) => {
    const panel = await open(page, target, verified);
    await expect(panel).toContainText("Verified");
    await expect(panel).toContainText("0 features off");
    await expect(panel.locator("details")).toHaveCount(0);
    await expect(panel).not.toContainText("aaaaaaaaaaaa");
  });

  for (const [name, fixture, label] of [["unverified", unverified, "Unverified"], ["holds", holds, "Verified with holds"]] as const) {
    test(`${target}: ${name} shows a keyboard-expandable feature list`, async ({ page }) => {
      const panel = await open(page, target, fixture);
      await expect(panel).toContainText(label);
      await expect(panel).toContainText("1 waiting for the session");
      const summary = panel.locator("summary");
      await expect(summary).toContainText("1 feature off");
      await expect(panel.getByText("This build has no terrain qualification.")).not.toBeVisible();
      await summary.focus();
      await page.keyboard.press("Enter");
      await expect(panel.getByText("Terrain / Carve", { exact: true })).toBeVisible();
      await expect(panel.getByText("This build has no terrain qualification.")).toBeVisible();
      await expect(panel.getByRole("listitem")).toHaveCount(1);
      await page.keyboard.press("Enter");
      await expect(panel.getByRole("list")).not.toBeVisible();
    });
  }

  test(`${target}: missing capabilities means unknown count, never zero off`, async ({ page }) => {
    const panel = await open(page, target, missing);
    await expect(panel).toContainText("Verified");
    await expect(panel).toContainText("Feature status is not available. Kiln has not reported this run’s features.");
    await expect(panel).not.toContainText("Start with Kiln");
    await expect(panel).not.toContainText("0 features off");
  });

  test(`${target}: a stale boot after a game update cannot inherit verification or holds`, async ({ page }) => {
    const panel = await open(page, target, { ...holds, stale: true,
      build: { sha256: "b".repeat(64), short: "fixture", known: false, from: "game", policy: "ask" } });
    await expect(panel).toContainText("Unverified");
    await expect(panel).toContainText("Feature status is not available. Start with Kiln to see this run’s features.");
    await expect(panel.locator("summary")).toHaveCount(0);
  });

  test(`${target}: a report from another process cannot supply a count`, async ({ page }) => {
    const panel = await open(page, target, { ...holds, capabilities: { ...holds.capabilities, pid: 999 } });
    await expect(panel).toContainText("Kiln has not reported this run’s features.");
    await expect(panel.locator("summary")).toHaveCount(0);
  });

  test(`${target}: many holds stay bounded in a short window and reasons stay text`, async ({ page }) => {
    await page.setViewportSize({ width: 1024, height: 640 });
    const reason = '<img src=x onerror="window.badReason=true">';
    const fixture = { ...holds, capabilities: { ...holds.capabilities,
      capabilities: Array.from({ length: 100 }, (_, i) => ({ name: `test.feature_${i}`, state: "unavailable", reason: "other-42", reasonText: reason, source: "core" })) } };
    const panel = await open(page, target, fixture);
    await panel.locator("summary").click();
    const list = panel.getByRole("list");
    expect((await list.boundingBox())!.height).toBeLessThanOrEqual(241);
    await expect(list.getByRole("listitem")).toHaveCount(100);
    await expect(list.locator("img")).toHaveCount(0);
    expect(await page.evaluate(() => document.documentElement.scrollWidth <= innerWidth)).toBe(true);
    if (target === "client") expect((await page.locator(".k-mods-list").boundingBox())!.height).toBeGreaterThanOrEqual(120);
    await test.info().attach(`${target}-feature-list`, { body: await page.screenshot(), contentType: "image/png" });
  });
}

test("a remote server has no local report: no always-unknown panel", async ({ page }) => {
  await page.goto("/#/servers/frostwood/overview");
  await page.locator(".k-splash").waitFor({ state: "detached" });
  await expect(page.locator(".k-sstats")).toBeVisible({ timeout: 30_000 });
  await expect(page.getByRole("region", { name: "Build & features", exact: true })).toHaveCount(0);
});
