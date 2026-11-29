// The admin pages' pickers in a real page (src/admin/pick): the creature picker where AlphaNovaLight found a text box
// (Kilnwarden's Raids > New group: the web harness with host.kind "kilnwarden" over a fake KAP socket), its keys, the
// stored id's name, the raw-id box and the text box where the server has no catalog; then, in the launcher's mock, the
// Spawn page, Give item, the Content and Game data pages' typed fields, and "Pick on the map".
// Their rows and rules are unit-tested (unit/admin-*-picker.test.tsx, admin-pick-*.test.ts*); here it is the focus,
// the keyboard and the ops that go out.
import { expect, test, type Page } from "@playwright/test";
import { kapServer } from "./fixtures/kapServer";

const HARNESS = (hash: string) => `/src/admin/harness/index.html?kap=ws://kap.test/kap#/servers/lab/admin/${hash}`;
const LOAD = { timeout: 30_000 };

async function kilnwardenHost(page: Page) {
  await page.addInitScript(() => { (window as unknown as { __kilnHarnessHost: unknown }).__kilnHarnessHost = { kind: "kilnwarden" }; });
}

test("the inspector enforces the creature field's own limits", async ({ page }) => {
  await kapServer(page, (world) => {
    world.nextEntity = 90000;
    world.run("creature_spawn", { what: "Enemy_Test_A_Melee", x: 0, y: 0, z: 0 });
  });
  await page.goto(HARNESS("creatures"));
  const card = page.locator(".k-card", { has: page.getByRole("heading", { name: "Inspect", exact: true }) });
  const entity = card.getByRole("textbox", { name: "Entity id" });
  await entity.fill("90000", LOAD);
  await entity.press("Enter");
  const field = card.getByLabel("Field", { exact: true });
  const box = card.getByRole("textbox", { name: "Value" });
  await field.selectOption("speed");
  await box.fill("21");
  await expect(box).toHaveAttribute("aria-invalid", "true");
  await field.selectOption("damage");
  await expect(box).toHaveAttribute("max", "1000");
  await field.selectOption("loot-slots");
  await expect(card.getByRole("textbox", { name: "Loot slots, at most" })).toHaveAttribute("max", "255");
});

test("a session with gamedata_set alone has no reset or first-edit Undo", async ({ page }) => {
  await kapServer(page, (world) => { world.ops = world.ops.filter((op) => op !== "gamedata_reset"); });
  await page.goto(HARNESS("gamedata"));
  await page.getByRole("radiogroup", { name: "Section" }).getByRole("radio", { name: "templates" }).click(LOAD);
  await page.getByRole("table", { name: "Entries" }).getByText("template_test_A").click(LOAD);
  await page.getByRole("button", { name: "Advanced: set a path by hand" }).click();
  await expect(page.getByRole("button", { name: "Reset", exact: true })).toHaveCount(0);
  await page.getByRole("button", { name: "More: Health.max" }).click();
  await expect(page.getByText("Set: 1 value(s) changed")).toBeVisible(LOAD);
  await expect(page.getByRole("button", { name: "Undo", exact: true })).toHaveCount(0);
});

test.describe("Kilnwarden's Raids > New group", () => {
  test("the Creature field is a picker: search, arrows, Enter, Esc; the stored id's name; a raw id", async ({ page }) => {
    await kilnwardenHost(page);
    const kap = await kapServer(page);
    await page.goto(HARNESS("raids"));
    await page.getByRole("button", { name: "Add group" }).click(LOAD);
    const form = page.locator(".k-card", { hasText: "New group" });
    const box = form.getByRole("combobox", { name: "Creature" });
    await expect(box).toBeVisible();
    await expect(box).toHaveAttribute("placeholder", "Search creatures by name");
    await expect(box).toHaveAttribute("aria-expanded", "false");

    // a click opens the whole catalog, in groups by kind, with the template name and the level beside each name
    await box.click();
    const list = page.getByRole("listbox", { name: "Creature" });
    await expect(list).toBeVisible(LOAD);
    await expect(box).toHaveAttribute("aria-expanded", "true");
    await expect(list.getByRole("group", { name: "Enemies" })).toBeVisible();
    await expect(list.getByRole("option").first()).toContainText("Creature");
    await expect(list.getByRole("option").first()).toContainText("Enemy_Test_");
    await expect(list.getByRole("option").first()).toContainText("level");
    // the open list is drawn over the page, not clipped by the picker's own box (an option below it can be clicked
    // where it is shown)
    const third = list.getByRole("option").nth(2);
    expect(await third.evaluate((el) => {
      const r = el.getBoundingClientRect();
      const at = document.elementFromPoint(r.left + r.width / 2, r.top + r.height / 2);
      return !!at && el.contains(at);
    })).toBe(true);

    // typing narrows it; the arrows move the highlight the box points at; Enter picks
    await box.fill("creature b");
    await expect(list.getByRole("option", { name: /Creature B/ })).toBeVisible();
    await expect(list.getByRole("option", { name: /Creature A/ })).toHaveCount(0);
    await box.press("ArrowDown");
    const active = await box.getAttribute("aria-activedescendant");
    expect(active).toBeTruthy();
    await expect(page.locator(`[id="${active}"]`)).toHaveAttribute("aria-selected", "true");
    await box.press("Enter");
    await expect(list).toBeHidden();
    await expect(box).toHaveValue("Creature B");
    await expect(form.locator(".ka-pick-id")).toHaveText("Enemy_Test_B_Ranged");
    await expect(box).toBeFocused();

    // Esc closes the list and nothing else
    await box.press("ArrowDown");
    await expect(list).toBeVisible();
    await box.press("Escape");
    await expect(list).toBeHidden();
    await expect(form).toBeVisible();
    await expect(box).toHaveValue("Creature B");

    // saved by template name, as before; the list names the creature
    await form.getByRole("textbox").first().fill("Pack B");
    await form.getByRole("button", { name: "Save" }).click();
    await expect(page.getByText("Group Pack B saved")).toBeVisible(LOAD);
    const sent = kap.frames.find((f) => f.t === "req" && f.op === "groups_set")?.args as { name: string; lines: { what: string; count: number }[] };
    expect(sent.name).toBe("Pack B");
    expect(sent.lines[0]).toMatchObject({ what: "Enemy_Test_B_Ranged", count: 3 });
    const row = page.getByRole("row", { name: /Pack B/ });
    await expect(row).toContainText("3× Creature B");

    // editing it shows the stored id's name; the raw-id box holds the id itself and takes another
    await row.getByRole("button", { name: "Edit" }).click();
    const edit = page.locator(".k-card", { hasText: "Edit Pack B" });
    await expect(edit.getByRole("combobox", { name: "Creature" })).toHaveValue("Creature B");
    await edit.getByRole("button", { name: "Advanced: paste a raw id" }).click();
    const raw = edit.getByRole("textbox", { name: "Creature" });
    await expect(raw).toHaveValue("Enemy_Test_B_Ranged");
    await expect(raw).toHaveAttribute("placeholder", "Variant id or template name");
    await raw.fill("Enemy_Test_C_Caster");
    await edit.getByRole("button", { name: "Back to the list" }).click();
    await expect(edit.getByRole("combobox", { name: "Creature" })).toHaveValue("Creature C");
  });

  test("a server without the creature catalog (an older Kiln.Admin, a role without the op): the text box, with a hint", async ({ page }) => {
    await kilnwardenHost(page);
    await kapServer(page, (world) => { world.ops = world.ops.filter((op) => op !== "creature_catalog"); });
    await page.goto(HARNESS("raids"));
    await page.getByRole("button", { name: "Add group" }).click(LOAD);
    const form = page.locator(".k-card", { hasText: "New group" });
    const box = form.getByRole("textbox", { name: "Creature" });
    await expect(box).toBeVisible();
    await expect(box).toHaveAttribute("placeholder", "Variant id or template name");
    await expect(form.getByRole("combobox", { name: "Creature" })).toHaveCount(0);
    await expect(form.getByText("This server doesn't list its creatures")).toBeVisible();
    await box.fill("Enemy_Test_A_Melee");
    await expect(box).toHaveValue("Enemy_Test_A_Melee");
  });
});

test.describe("the launcher's own pages (mock mode)", () => {
  test("Spawn: a creature from the list, spawned by its template GUID", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/spawn");
    const box = page.getByRole("combobox", { name: "Creature" });
    await expect(box).toBeVisible(LOAD);
    await box.fill("creature a");
    await expect(page.getByRole("listbox").getByRole("option", { name: /Creature A/ })).toBeVisible(LOAD);
    await box.press("ArrowDown");
    await box.press("Enter");
    await expect(box).toHaveValue("Creature A");
    await page.getByRole("button", { name: "Spawn", exact: true }).click();
    await expect(page.getByText("Spawned 1 × Creature A")).toBeVisible(LOAD);
  });

  test("Players > Give an item: the item picker lists category and rarity; the amount is a stepper", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/players");
    const box = page.getByRole("combobox", { name: "Give an item" });
    await expect(box).toBeVisible(LOAD);
    await box.fill("sword");
    const list = page.getByRole("listbox");
    const first = list.getByRole("option").first();
    await expect(first).toContainText("Test Sword T1", LOAD);
    await expect(first).toContainText("Weapons");
    await expect(first).toContainText("#");
    await first.click();
    await expect(box).toHaveValue("Test Sword T1");
    const amount = page.getByRole("group", { name: "Amount" });
    await amount.getByRole("button", { name: "More: Amount" }).click();
    await expect(amount.getByRole("textbox")).toHaveValue("2");
    await expect(page.getByRole("radiogroup", { name: "Rarity" })).toBeVisible();
    await page.getByRole("button", { name: "Give", exact: true }).click();
    await expect(page.getByText(/Gave 2 × Test Sword T1/)).toBeVisible(LOAD);
  });

  test("Content: an entry found by name in groups by kind; its fields are typed controls with the game's value and a reset", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/content");
    const box = page.getByRole("combobox", { name: "Look up" });
    await expect(box).toBeVisible(LOAD);
    await box.fill("sword_t1");
    const list = page.getByRole("listbox");
    await expect(list.getByRole("group", { name: "Items" })).toBeVisible(LOAD);
    await expect(list.getByRole("group", { name: "Recipes" })).toBeVisible();
    await list.getByRole("group", { name: "Items" }).getByRole("option", { name: /Test_Weapon_Sword_T1/ }).click();
    // an enum is a segmented choice: one click changes it, and the row then shows the game's value and Reset
    const rarity = page.getByRole("row", { name: /^rarity/ });
    await expect(rarity.getByRole("radiogroup")).toBeVisible(LOAD);
    const was = await rarity.getByRole("radio", { checked: true }).innerText();
    const other = was === "Rare" ? "Epic" : "Rare";
    await rarity.getByRole("radio", { name: other, exact: true }).click();
    await expect(page.getByText(`Test_Weapon_Sword_T1.rarity = ${other}`)).toBeVisible(LOAD);
    await expect(rarity.getByRole("radio", { name: other, exact: true })).toBeChecked();
    await expect(rarity).toContainText(was);
    await rarity.getByRole("button", { name: "Reset" }).click();
    await expect(rarity.getByRole("radio", { name: was, exact: true })).toBeChecked(LOAD);
    // a recipe's ingredients are rows with a quantity stepper
    await box.fill("Recipe_Test_Weapon_Sword_T1");
    await list.getByRole("group", { name: "Recipes" }).getByRole("option", { name: /Recipe_Test_Weapon_Sword_T1/ }).click(LOAD);
    const needs = page.getByRole("group", { name: "Needs" });
    await expect(needs).toContainText("Test_Material_Logs_T1", LOAD);
    await needs.getByRole("button", { name: "More: inputs[0].count" }).click();
    await expect(page.getByText("Recipe_Test_Weapon_Sword_T1.inputs[0].count = 7")).toBeVisible(LOAD);
  });

  test("a drop stack edit addresses the selected stack's native field", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/content");
    await page.getByRole("combobox", { name: "Look up" }).fill("Drop_Test_Creature_A", LOAD);
    await page.getByRole("listbox").getByRole("option", { name: /Drop_Test_Creature_A/ }).click();
    const table = page.getByRole("table").filter({ has: page.getByRole("columnheader", { name: "Chance" }) });
    await table.getByRole("button", { name: "More: [1].countMax", exact: true }).click();
    await expect(page.getByText("Drop_Test_Creature_A.[1].countMax = 2")).toBeVisible(LOAD);
  });

  test("Game data: a section's entries, values as steppers, a reset per field", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/gamedata");
    await page.getByRole("radiogroup", { name: "Section" }).getByRole("radio", { name: "templates" }).click(LOAD);
    await page.getByRole("table", { name: "Entries" }).getByText("template_test_A").click(LOAD);
    const health = page.getByRole("row", { name: /^Health\.max/ });
    await expect(health.getByRole("textbox")).toHaveValue("100", LOAD);
    await expect(health.getByRole("button", { name: "Reset" })).toHaveCount(0);
    await health.getByRole("button", { name: "More: Health.max" }).click();
    await expect(page.getByText("Set: 1 value(s) changed")).toBeVisible(LOAD);
    await expect(health.getByRole("textbox")).toHaveValue("105", LOAD);  // a fraction of that size steps by 5
    await health.getByRole("button", { name: "Reset" }).click();
    await expect(health.getByRole("textbox")).toHaveValue("100", LOAD);
    // another section: the rows are the entry's own leaves (gamedata_get answers the entry's node around them), and a
    // step sets that path
    await page.getByRole("radiogroup", { name: "Section" }).getByRole("radio", { name: "buffs" }).click();
    await page.getByRole("table", { name: "Entries" }).getByText("buff_test_A").click(LOAD);
    const buffHealth = page.getByRole("row", { name: /^Health\.max/ });
    await expect(buffHealth.getByRole("textbox")).toHaveValue("100", LOAD);
    await expect(page.getByRole("row", { name: /^address/ })).toHaveCount(0);
    await buffHealth.getByRole("button", { name: "More: Health.max" }).click();
    await expect(buffHealth.getByRole("textbox")).toHaveValue("101", LOAD);  // no type named here: a whole number steps by 1
    // the picker finds an entry of any section by name
    const box = page.getByRole("combobox", { name: "Search" });
    await page.getByRole("radiogroup", { name: "Section" }).getByRole("radio", { name: "All" }).click();
    await box.fill("buff_test_B");
    await page.getByRole("listbox").getByRole("option", { name: /buff_test_B/ }).click(LOAD);
    await expect(page.getByRole("heading", { name: "buff_test_B" })).toBeVisible(LOAD);
  });

  test("coordinates: Pick on the map opens the map in a dialog, and Use this spot fills the boxes", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/spawn");
    await page.getByLabel("Where").selectOption({ label: "At coordinates" }, LOAD);
    await page.getByRole("button", { name: "Pick on the map" }).click();
    const dialog = page.getByRole("dialog", { name: /Pick a spot on the map/ });
    await expect(dialog).toBeVisible();
    const map = dialog.locator(".ka-map.leaflet-container");
    await expect(map).toBeVisible(LOAD);
    await page.waitForTimeout(500); // the dialog's fade in, the map's first size
    const b = (await map.boundingBox())!;
    await page.mouse.click(b.x + b.width / 2, b.y + b.height / 2, { button: "right" });
    await dialog.locator(".ka-map-menu").getByText("Use this spot", { exact: true }).click(LOAD);
    await expect(dialog).toBeHidden();
    await expect(page.locator("input[aria-label=x]")).not.toHaveValue("");
    await expect(page.locator("input[aria-label=z]")).not.toHaveValue("");
  });
});
