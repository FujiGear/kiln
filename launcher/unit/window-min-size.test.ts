// The launcher window's smallest size (src-tauri/tauri.conf.json). HadToRegister 12-02: the window stops shrinking just
// before Check for updates would leave the main list's bar for its More menu. Measured on Play (the vite dev server's
// browser mock in Chromium, English, Alegreya Sans): with no Notes and no Last adds it never leaves (it needs a 356 px
// list, the list is never under 400); with both shown it stays from 1110 px wide (any height from 800 up; 1066 at 640),
// 1121 with a two-digit Notes count. 1130 keeps a few pixels for another web view's text. Never wider than the Steam
// Deck's 1280x800 screen, and the pages' own floor (src/theme/base.css .k-app) is not above it.
import { expect, test } from "bun:test";
import { readFileSync } from "node:fs";
import conf from "../src-tauri/tauri.conf.json" with { type: "json" };

const MEASURED = 1121;
const DECK = { width: 1280, height: 800 };

test("the window's minimum keeps Check for updates on the bar and fits a Steam Deck's screen", () => {
  const [win] = conf.app.windows;
  expect(win.minWidth).toBe(1130);
  expect(win.minWidth).toBeGreaterThanOrEqual(MEASURED);
  expect(win.minWidth).toBeLessThanOrEqual(DECK.width);
  expect(win.minHeight).toBe(640);
  expect(win.minHeight).toBeLessThanOrEqual(DECK.height);
  // the first start's size is not under the minimum
  expect(win.width).toBeGreaterThanOrEqual(win.minWidth);
  expect(win.height).toBeGreaterThanOrEqual(win.minHeight);
});

test("the pages' own floor is not above the window's minimum (it would cut them off there)", () => {
  const css = readFileSync(new URL("../src/theme/base.css", import.meta.url), "utf8");
  const app = /\.k-app \{[^}]*\}/.exec(css)?.[0] ?? "";
  const floor = (prop: string) => Number(new RegExp(`(?:^|[ ;{])${prop}: (\\d+)px`).exec(app)?.[1]);
  const [win] = conf.app.windows;
  expect(floor("min-width")).toBeLessThanOrEqual(win.minWidth);
  expect(floor("min-height")).toBeLessThanOrEqual(win.minHeight);
});
