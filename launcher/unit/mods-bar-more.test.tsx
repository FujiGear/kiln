// The main list's More button while bar links are in its menu (src/pages/mods/barMore.tsx, HadToRegister 12-02): its
// name and tooltip name those links, an ember dot shows only then, and it pulses when a link newly goes into the menu:
// not when links come back or nothing changed, not for the bar as it opened, and never under reduced motion.
import { afterEach, beforeEach, expect, test } from "bun:test";
import { createElement } from "react";
import { renderToStaticMarkup } from "react-dom/server";
import { registerLocale, setLanguage, t } from "../src/i18n";
import ru from "../src/i18n/ru.json" with { type: "json" };
import { MoreIcon, moreLabel, overflowWatch } from "../src/pages/mods/barMore";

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

const icon = (inMenu: number, on = false) => renderToStaticMarkup(createElement(MoreIcon, { inMenu, pulse: { n: 1, on } }));

test("the dot shows only while links are in the menu, and the pulse only while one plays", () => {
  expect(icon(0)).not.toContain("k-more-dot");
  expect(icon(0, true)).not.toContain("k-more-pulse");
  expect(icon(1)).toContain("k-more-dot");
  expect(icon(2)).toContain("k-more-dot");
  expect(icon(1)).not.toContain("k-more-pulse");
  expect(icon(1, true)).toContain("k-more-pulse");
  // the dots themselves, always
  for (const n of [0, 1]) expect(icon(n)).toContain("<svg");
});

const LINKS = ["order", "updates", "engines", "catalog"];
/** A watch over the bar's four links: `see(inMenu, reducedMotion)` says whether that painted bar pulses. */
const watch = () => {
  const w = overflowWatch();
  return (inMenu: string[], reduced = false) => w(LINKS, inMenu, reduced);
};

test("a pulse when the menu gains a link, also when another one goes in after it", () => {
  const see = watch();
  expect(see([])).toBe(false);
  expect(see(["catalog"])).toBe(true);
  expect(see(["engines", "catalog"])).toBe(true);
  // a link swapped for another: one is new in the menu
  expect(see(["order", "catalog"])).toBe(true);
});

test("no pulse when links only come back to the bar or nothing changed", () => {
  const see = watch();
  see([]);
  expect(see(["engines", "catalog"])).toBe(true);
  expect(see(["engines", "catalog"])).toBe(false);
  expect(see(["catalog"])).toBe(false);
  expect(see([])).toBe(false);
  expect(see([])).toBe(false);
  // gone and back: in the menu again, so it pulses again
  expect(see(["catalog"])).toBe(true);
});

test("no pulse for the bar as it opened, even with links already in the menu", () => {
  const see = watch();
  expect(see(["engines", "catalog"])).toBe(false);
  expect(see(["engines", "catalog"])).toBe(false);
});

test("no pulse when the bar's links themselves change (the mods came in: Check for updates pushed Catalog in)", () => {
  const w = overflowWatch();
  // Play painted before the list's mods: no Check for updates yet, every link on the bar
  expect(w(["order", "engines", "catalog"], [], false)).toBe(false);
  expect(w(LINKS, ["catalog"], false)).toBe(false);
  // from there on the window decides
  expect(w(LINKS, ["engines", "catalog"], false)).toBe(true);
});

test("no pulse under reduced motion, and the next growth with motion back pulses", () => {
  const see = watch();
  see([], true);
  expect(see(["catalog"], true)).toBe(false);
  expect(see(["engines", "catalog"], true)).toBe(false);
  // the set it saw under reduced motion counts: the same set later is no news
  expect(see(["engines", "catalog"])).toBe(false);
  expect(see(["order", "engines", "catalog"])).toBe(true);
});
