// The main list's More button while bar links are in its menu (src/pages/mods/barMore.tsx, HadToRegister 12-02): its
// name and tooltip name those links, and an ember dot shows only then. What flies when (the genie) is in
// mods-bar-genie.test.ts.
import { afterEach, beforeEach, expect, test } from "bun:test";
import { createElement } from "react";
import { renderToStaticMarkup } from "react-dom/server";
import { registerLocale, setLanguage, t } from "../src/i18n";
import ru from "../src/i18n/ru.json" with { type: "json" };
import { MoreDot, moreLabel } from "../src/pages/mods/barMore";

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
