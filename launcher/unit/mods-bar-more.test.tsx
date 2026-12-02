// The main list's More button while bar links are in its menu (src/pages/mods/barMore.tsx, HadToRegister 12-02): its
// name and tooltip name those links, and an ember dot shows only then; links that glide after a jump start inside the
// row. What flies when (the genie) is in mods-bar-genie.test.ts.
import { afterEach, beforeEach, expect, test } from "bun:test";
import { createElement } from "react";
import { renderToStaticMarkup } from "react-dom/server";
import { registerLocale, setLanguage, t } from "../src/i18n";
import ru from "../src/i18n/ru.json" with { type: "json" };
import { MoreDot, intoRow, moreLabel } from "../src/pages/mods/barMore";

beforeEach(() => setLanguage("en"));
afterEach(() => setLanguage("en"));

test("the name is the plain one with every link on the bar, else it names the links in the menu", () => {
  expect(moreLabel(t, [])).toBe("More list actions");
  expect(moreLabel(t, ["Catalog"])).toBe("More: Catalog");
  expect(moreLabel(t, ["Engines", "Catalog"])).toBe("More: Engines, Catalog");
  expect(moreLabel(t, ["Check for updates", "Load order", "Engines", "Catalog"])).toBe("More: Check for updates, Load order, Engines, Catalog");
});

// Russian, as editor-i18n.test.ts registers it too: a registered language stays for the other files of the run (i18n.test.ts
// expects German and French to have none)
test("the name follows the launcher's language", () => {
  registerLocale("ru", ru);
  setLanguage("ru");
  expect(moreLabel(t, [])).toBe("Другие действия списка");
  expect(moreLabel(t, ["Движки", "Каталог"])).toStartWith("Ещё: Движки");
  expect(moreLabel(t, ["Движки", "Каталог"])).toEndWith("Каталог");
});

const dot = (inMenu: number) => renderToStaticMarkup(createElement(MoreDot, { inMenu }));

test("the dot shows only while links are in the menu", () => {
  expect(dot(0)).toBe("");
  expect(dot(1)).toBe('<span class="k-more-dot" aria-hidden="true"></span>');
  expect(dot(2)).toBe(dot(1));
});

test("links seen past the row's ends start inside it, together: moved by the one amount that brings them all in", () => {
  const row = { left: 74, right: 506 };
  const box = (left: number, width: number) => ({ left, width, top: 0, height: 20 });
  // the window jumped narrower: the row overflowed to the left (it is right-aligned)
  expect(intoRow([box(-115.6, 120), box(18, 75)], row)).toBeCloseTo(189.6);
  // within the row (or half a pixel out): as seen
  expect(intoRow([box(74, 120), box(208, 75)], row)).toBe(0);
  expect(intoRow([box(73.6, 120)], row)).toBe(0);
  // past the right end: moved left, never past the left one
  expect(intoRow([box(400, 120)], row)).toBe(-14);
  expect(intoRow([box(80, 500)], row)).toBe(-6);
  expect(intoRow([], row)).toBe(0);
});
