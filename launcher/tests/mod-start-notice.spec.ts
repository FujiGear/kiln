// The Play page's strip of mods that did not start at the last start (shell/ModStartNotice.tsx), from the mock's
// `?modsFailed` start (HadToRegister's of 2026-12-01). With SHOTS=<dir> it also draws the strip to <dir>/play-mod-start-notice.png.
import { expect, test } from "@playwright/test";

const OUT = process.env.SHOTS ?? "";

test("names each mod with one line, and OK hides it for that start", async ({ page }) => {
  await page.emulateMedia({ reducedMotion: "reduce" });
  await page.goto("/?mock=1&modsFailed#/");
  // the mock's seeded refusal is another strip: out of the way
  const refused = page.locator(".k-banner", { hasText: "Refused" }).getByRole("button", { name: "Dismiss" });
  if (await refused.count()) await refused.click();
  const notice = page.getByTestId("mod-start-notice");
  await expect(notice).toBeVisible();
  await expect(page.locator(".k-banner-title", { hasText: "4 mods did not start" })).toBeVisible();
  await expect(notice.locator("li").first()).toContainText("Hollow Halls Progression");
  await expect(notice.locator("li").first()).toContainText("Needs an update from its author for this game build.");
  await expect(notice.locator("li", { hasText: "xhl-vein-mining" })).toContainText("Failed while starting (see Logs).");
  // the id is only in the hover
  await expect(notice.locator("li").first()).toHaveAttribute("title", /^hollow-halls-progression · Greeneye Loader/);
  if (OUT) {
    await page.waitForTimeout(1600); // the start splash fades out first
    await page.locator(".k-hero-banner").screenshot({ path: `${OUT}/play-mod-start-notice.png` });
    await page.screenshot({ path: `${OUT}/play-mod-start-notice-page.png` });
  }
  // HadToRegister found "Dismiss" unclear on this strip: it says OK
  await expect(page.getByTestId("mod-start-dismiss")).toHaveText("OK");
  await page.getByTestId("mod-start-dismiss").click();
  await expect(notice).toHaveCount(0);
  await page.reload();
  await expect(page.locator(".k-hero-name")).toBeVisible();
  await expect(page.getByTestId("mod-start-notice")).toHaveCount(0);
});
