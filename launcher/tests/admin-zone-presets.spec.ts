// Kilnwarden's zone presets (0.2.0-dev.32.1, AlphaNovaLight), in a plain page as Kilnwarden hosts the admin
// pages (src/admin/harness with host.kind "kilnwarden" and the protect features switched on, the fake KAP/1 server of
// fixtures/kapServer.ts over the mock Kiln.Admin, which keeps the contract's heal, calm, zoneEffects and calmActive):
// the map's "New zone here…" with the two tiles and "Advanced…", what each sends, the PvP-mode note, a zone's kind in
// its popup and its colour, no radius to change on a base's zone; the Zones page's tiles, fields and badges; and that
// the Kiln Launcher and a web host that is not Kilnwarden show the forms as they were.
import { expect, test, type Page } from "@playwright/test";
import { kapServer, type Frame } from "./fixtures/kapServer";
import type { MockWorld } from "../src/admin/mock/world";

const HARNESS = (hash: string) => `/src/admin/harness/index.html?kap=ws://kap.test/kap#/servers/lab/admin/${hash}`;
const LOAD = { timeout: 30_000 };
const AT = { x: 3000, y: 50, z: 2000 };

/** Kilnwarden's host: its kind, and the zones' kinds and fields switched on as its web entry does. */
async function kilnwarden(page: Page, hash: string, setup: (world: MockWorld) => void = () => undefined) {
  await page.addInitScript(() => {
    const w = window as unknown as Record<string, unknown>;
    w.__kilnHarnessHost = { kind: "kilnwarden" };
    w.__kilnHarnessProtect = true;
  });
  const kap = await kapServer(page, setup);
  await page.goto(HARNESS(hash));
  return kap;
}

const sent = (frames: Frame[], op: string) => frames.filter((f) => f.t === "req" && f.op === op).map((f) => f.args as Record<string, unknown>);

/** Opens "New zone here…" on a spot of the map with nothing of the fixture near it (`fx`, `fy`: where, as parts of the map). */
async function newZoneHere(page: Page, fx = 0.6, fy = 0.4) {
  await expect(page.locator(".ka-map.leaflet-container")).toBeVisible(LOAD);
  await expect(page.locator(".ka-player").first()).toBeVisible(LOAD);
  const box = (await page.locator(".ka-map").boundingBox())!;
  await page.mouse.click(box.x + box.width * fx, box.y + box.height * fy, { button: "right" });
  const menu = page.locator(".ka-map-menu");
  await menu.getByRole("menuitem", { name: "New zone here…" }).click();
  await expect(menu.getByPlaceholder("Zone name")).toBeVisible();
  return menu;
}

test.describe("the map's New zone here", () => {
  test("name and radius, then the two tiles and Advanced; a PvP zone is sent with nothing else changed and drawn in ember", async ({ page }) => {
    const kap = await kilnwarden(page, "map");
    const menu = await newZoneHere(page);
    const kinds = menu.getByRole("radiogroup", { name: "Kind of zone" });
    await expect(kinds.getByRole("radio")).toHaveCount(3);
    const pvp = page.getByTestId("zone-kind-pvp"), safe = page.getByTestId("zone-kind-safe"), advanced = page.getByTestId("zone-kind-advanced");
    await expect(pvp).toContainText("PvP zone");
    await expect(pvp).toContainText("Players may fight each other here. Nothing else changes.");
    await expect(safe).toContainText("Safe zone");
    // a new safe zone starts with healing off (opt-in) and enemies kept off: the tile says only what it will do
    await expect(safe).toContainText("No PvP. Enemies leave players inside alone.");
    await expect(safe).not.toContainText("Heals");
    await expect(advanced).toHaveText("Advanced…");
    // nothing is picked yet: no checkboxes, nothing to add
    await expect(menu.getByRole("checkbox")).toHaveCount(0);
    await expect(menu.getByRole("button", { name: "Add zone" })).toHaveCount(0);
    await expect(page.locator(".ka-zone-handle")).not.toHaveAttribute("data-look", /./);

    await pvp.click();
    await expect(pvp).toHaveAttribute("aria-checked", "true");
    await expect(safe).toHaveAttribute("aria-checked", "false");
    // the circle being drawn takes the tile's colour
    await expect(page.locator(".ka-zone-handle")).toHaveAttribute("data-look", "pvp");
    await safe.click();
    await expect(page.locator(".ka-zone-handle")).toHaveAttribute("data-look", "safe");
    // the arrows move the choice, as in any radio group
    await safe.press("ArrowUp");
    await expect(pvp).toHaveAttribute("aria-checked", "true");
    await expect(pvp).toBeFocused();

    await menu.getByPlaceholder("Zone name").fill("Duel ring");
    await menu.getByRole("button", { name: "Add zone" }).click();
    await expect.poll(() => sent(kap.frames, "zones_add")[0]).toMatchObject({ name: "Duel ring", radius: 30, deny: [], owners: [], allowAdmins: true, kinds: null, base: null, pvp: "arena", heal: null, calm: false });
    // no question about owners: the zone refuses nothing
    await expect(page.getByRole("dialog")).toHaveCount(0);
    await expect(page.locator(".ka-zone.ka-zone-pvp span", { hasText: "Duel ring" })).toBeVisible();
    await expect(menu).toHaveCount(0);
  });

  test("a safe zone: the heal and calm switches sit on its tile (heal off, calm on for a new zone) and are sent as they stand", async ({ page }) => {
    const kap = await kilnwarden(page, "map");
    const menu = await newZoneHere(page);
    // the switches come with the tile
    await expect(page.getByTestId("zone-safe-heal")).toHaveCount(0);
    await page.getByTestId("zone-kind-safe").click();
    const heal = page.getByTestId("zone-safe-heal"), calm = page.getByTestId("zone-safe-calm");
    await expect(heal).toContainText("Heal players inside");
    await expect(heal).toContainText("4 % of their health every 2 s");
    await expect(calm).toContainText("Enemies leave players alone");
    await expect(calm).toContainText("Bosses too.");
    // healing is opt-in: a new safe zone starts with it off, enemies kept off; the tile does not claim healing
    const safe = page.getByTestId("zone-kind-safe");
    await expect(heal.getByRole("switch")).not.toBeChecked();
    await expect(calm.getByRole("switch")).toBeChecked();
    await expect(safe).toContainText("No PvP. Enemies leave players inside alone.");
    // switched on, the tile says it heals; both off, it says only that there is no PvP
    await heal.click();
    await expect(heal.getByRole("switch")).toBeChecked();
    await expect(safe).toContainText("No PvP. Heals players inside; enemies leave them alone.");
    await calm.click();
    await expect(safe).toContainText("No PvP. Heals players inside.");
    await heal.click();
    await expect(safe).toContainText("No PvP: players cannot hurt each other here.");
    await heal.click();
    await menu.getByPlaceholder("Zone name").fill("Haven");
    await menu.getByRole("button", { name: "Add zone" }).click();
    await expect.poll(() => sent(kap.frames, "zones_add")[0]).toMatchObject({ name: "Haven", deny: [], owners: [], allowAdmins: true, kinds: null, base: null, pvp: "safe", heal: 4, calm: false });
    await expect(page.locator(".ka-zone.ka-zone-safe span", { hasText: "Haven" })).toBeVisible();
    // the next one, both switches as they come: no healing, calm
    const again = await newZoneHere(page, 0.7, 0.3);
    await page.getByTestId("zone-kind-safe").click();
    await again.getByPlaceholder("Zone name").fill("Haven two");
    await again.getByRole("button", { name: "Add zone" }).click();
    await expect.poll(() => sent(kap.frames, "zones_add")[1]).toMatchObject({ name: "Haven two", pvp: "safe", heal: null, calm: true });
  });

  test("a server that lists no zone effects: the safe tile has no switches and says only what it does; neither key is sent", async ({ page }) => {
    const kap = await kilnwarden(page, "map", (w) => { w.zoneEffects = null; });
    const menu = await newZoneHere(page);
    const safe = page.getByTestId("zone-kind-safe");
    await expect(safe).toContainText("No PvP: players cannot hurt each other here.");
    await safe.click();
    await expect(page.getByTestId("zone-safe-heal")).toHaveCount(0);
    await expect(page.getByTestId("zone-safe-calm")).toHaveCount(0);
    await menu.getByPlaceholder("Zone name").fill("Truce");
    await menu.getByRole("button", { name: "Add zone" }).click();
    await expect.poll(() => sent(kap.frames, "zones_add")[0]).toMatchObject({ name: "Truce", deny: [], pvp: "safe" });
    const args = sent(kap.frames, "zones_add")[0];
    expect("heal" in args || "calm" in args).toBe(false);
  });

  test("only the effect the server lists has its switch; calm that cannot work here says why", async ({ page }) => {
    await kilnwarden(page, "map", (w) => { w.zoneEffects = ["calm"]; w.calmOff = "combat.shelter is not available"; });
    await newZoneHere(page);
    const safe = page.getByTestId("zone-kind-safe");
    await expect(safe).toContainText("No PvP. Enemies leave players inside alone.");
    await safe.click();
    await expect(page.getByTestId("zone-safe-heal")).toHaveCount(0);
    await expect(page.getByTestId("zone-safe-calm").getByRole("switch")).toBeChecked();
    await expect(page.getByTestId("zone-calm-note")).toHaveText("Enemies are not kept off here now: combat.shelter is not available");
    await page.getByTestId("zone-safe-calm").click();
    await expect(page.getByTestId("zone-calm-note")).toHaveCount(0);
  });

  test("Advanced is the form as it was: the checkboxes and Owners…, sent with the older fields only", async ({ page }) => {
    const kap = await kilnwarden(page, "map");
    const menu = await newZoneHere(page);
    await page.getByTestId("zone-kind-advanced").click();
    await expect(page.getByTestId("zone-kind-advanced")).toHaveAttribute("aria-checked", "true");
    await expect(menu.getByRole("checkbox")).toHaveCount(7);
    await expect(menu.getByRole("checkbox", { name: "Build", exact: true })).toBeChecked();
    await expect(menu.getByRole("checkbox", { name: "Craft" })).not.toBeChecked();
    await expect(menu.getByRole("button", { name: "Owners…" })).toBeVisible();
    await expect(page.locator(".ka-zone-handle")).not.toHaveAttribute("data-look", /./);
    await menu.getByPlaceholder("Zone name").fill("Yard");
    await menu.getByRole("button", { name: "Add zone" }).click();
    await expect.poll(() => sent(kap.frames, "zones_add")[0]).toMatchObject({ name: "Yard", deny: ["build", "break", "terraform", "interact", "loot"], owners: [], allowAdmins: true });
    expect(Object.keys(sent(kap.frames, "zones_add")[0]).sort()).toEqual(["allowAdmins", "deny", "name", "owners", "radius", "x", "y", "z"]);
    await expect(page.locator(".ka-zone.ka-zone-plain span", { hasText: "Yard" })).toBeVisible();
  });
});

test.describe("the PvP tile's note on the server's PvP mode", () => {
  test("PvP off: Allow PvP in PvP zones asks as the Teams page does, then sends pvp_set arenas, and the note goes", async ({ page }) => {
    const kap = await kilnwarden(page, "map");
    await newZoneHere(page);
    await expect(page.getByTestId("zone-pvp-mode-note")).toHaveCount(0);
    await page.getByTestId("zone-kind-pvp").click();
    const note = page.getByTestId("zone-pvp-mode-note");
    await expect(note).toContainText("PvP is off on this server, so nobody can fight here yet.");
    // PvP goes on for the whole server: the Teams page's question first, and nothing is sent until it is answered
    const ask = page.getByRole("dialog", { name: "Turn PvP on (PvP zones only)?" });
    await note.getByRole("button", { name: "Allow PvP in PvP zones" }).click();
    await expect(ask).toContainText("Players' weapon, arrow and spell hits will hurt other players.");
    await ask.getByRole("button", { name: "Cancel" }).click();
    await expect(ask).toHaveCount(0);
    expect(sent(kap.frames, "pvp_set")).toEqual([]);
    // the zone's form is still there, its tile still picked
    await expect(page.getByTestId("zone-kind-pvp")).toHaveAttribute("aria-checked", "true");
    await note.getByRole("button", { name: "Allow PvP in PvP zones" }).click();
    await ask.getByRole("button", { name: "Turn on" }).click();
    await expect.poll(() => sent(kap.frames, "pvp_set")).toEqual([{ mode: "arenas" }]);
    await expect(page.getByText("PvP is now allowed in PvP zones.")).toBeVisible();
    await expect(note).toHaveCount(0);
  });

  test("PvP off, for a role that may not set it: the note says who can, with no button", async ({ page }) => {
    const kap = await kilnwarden(page, "map", (w) => { w.ops = w.ops.filter((o) => o !== "pvp_set"); });
    await newZoneHere(page);
    await page.getByTestId("zone-kind-pvp").click();
    const note = page.getByTestId("zone-pvp-mode-note");
    await expect(note).toHaveText("PvP is off on this server, so nobody can fight here yet. An admin can allow it on the Teams & PvP page.");
    await expect(note.getByRole("button")).toHaveCount(0);
    expect(sent(kap.frames, "pvp_set")).toEqual([]);
  });

  test("PvP everywhere: the zone matters only in PvP zones only; PvP zones only: no note", async ({ page }) => {
    await kilnwarden(page, "map", (w) => { w.run("pvp_set", { mode: "everywhere" }); });
    await newZoneHere(page);
    await page.getByTestId("zone-kind-pvp").click();
    await expect(page.getByTestId("zone-pvp-mode-note")).toHaveText("PvP is on everywhere, so this zone changes nothing now. It matters when PvP is set to “PvP zones only”.");
    await expect(page.getByTestId("zone-pvp-mode-note").getByRole("button")).toHaveCount(0);
  });

  test("PvP zones only: the tile needs no note", async ({ page }) => {
    const kap = await kilnwarden(page, "map", (w) => { w.run("pvp_set", { mode: "arenas" }); });
    await newZoneHere(page);
    await page.getByTestId("zone-kind-pvp").click();
    await expect.poll(() => kap.frames.some((f) => f.t === "req" && f.op === "pvp_get")).toBe(true);
    await expect(page.getByRole("button", { name: "Add zone" })).toBeVisible();
    await expect(page.getByTestId("zone-pvp-mode-note")).toHaveCount(0);
  });
});

/** A PvP zone, a safe zone that heals and is calm, and a safe zone on the first base, beside the fixture's two zones. */
function kindsOfZones(w: MockWorld) {
  w.run("zones_add", { name: "Duel ring", ...AT, radius: 40, deny: [], pvp: "arena" });
  w.run("zones_add", { name: "Haven", x: 3600, y: 50, z: 3600, radius: 60, deny: [], pvp: "safe", heal: 4, calm: true });
  w.run("zones_add", { name: "Hall grounds", base: "6f1c2a90-0000-4000-8000-000000000001", deny: ["spawn"], pvp: "safe" });
}

test.describe("zones on the map, by kind", () => {
  test("each zone in its kind's colour; its popup says what it is; a zone that follows a base has no radius to change", async ({ page }) => {
    await kilnwarden(page, "map", kindsOfZones);
    await expect(page.locator(".ka-map.leaflet-container")).toBeVisible(LOAD);
    await expect(page.locator(".ka-zone.ka-zone-pvp")).toHaveCount(1, LOAD);
    await expect(page.locator(".ka-zone.ka-zone-safe")).toHaveCount(2);
    await expect(page.locator(".ka-zone.ka-zone-plain")).toHaveCount(2);  // the fixture's two protection zones
    const menu = page.locator(".ka-map-menu");
    // the zones stand close at the whole world's zoom: the Live tab shows each, then its label is clicked
    const open = async (name: string) => {
      await page.locator(".ka-map-lrow", { hasText: name }).getByRole("button", { name: "Show" }).click();
      await page.locator(".ka-zone span", { hasText: name }).click();
      await expect(menu.locator(".ka-map-mh b")).toHaveText(`⛉ ${name}`);
    };
    await open("Duel ring");
    await expect(menu.locator(".ka-map-mh small")).toHaveText("PvP zone · 40 m");
    await expect(menu.getByRole("menuitem", { name: "Change the radius…" })).toBeVisible();
    // changing its radius draws it in its own colour
    await menu.getByRole("menuitem", { name: "Change the radius…" }).click();
    await expect(page.locator(".ka-zone-handle")).toHaveAttribute("data-look", "pvp");
    await open("Haven");
    await expect(menu.locator(".ka-map-mh small")).toHaveText("Safe zone · heals · calm · 60 m");
    await open("Hall grounds");
    await expect(menu.locator(".ka-map-mh small")).toHaveText("Safe zone · follows a base · refuses Enemy spawns");
    await expect(menu.getByRole("menuitem", { name: "Edit on the Zones page" })).toBeVisible();
    await expect(menu.getByRole("menuitem", { name: "Change the radius…" })).toHaveCount(0);
    await open("Spawn village");
    await expect(menu.locator(".ka-map-mh small")).toHaveText("60 m · refuses Build, Dismantle, Dig & terraform, Open & use, Loot & harvest");
    // the Live tab's zones say their kind too
    await expect(page.locator(".ka-map-lrow", { hasText: "Haven" })).toContainText("Safe zone · heals · calm · 60 m");
  });
});

test.describe("the Zones page", () => {
  test("Add a zone starts with the tiles; a preset asks for a name, a radius and a centre, and is added without the owners question", async ({ page }) => {
    const kap = await kilnwarden(page, "zones");
    const form = page.locator("form", { has: page.getByText("Add a zone", { exact: true }) });
    const pvp = form.getByTestId("zone-kind-pvp"), safe = form.getByTestId("zone-kind-safe"), custom = form.getByTestId("zone-kind-advanced");
    await expect(pvp).toBeVisible(LOAD);
    await expect(custom).toContainText("Custom");
    // no kind yet: the tiles alone
    await expect(form.locator("#zone-name")).toHaveCount(0);
    await expect(form.getByRole("button", { name: "Add zone" })).toHaveCount(0);
    await safe.click();
    await expect(form.locator("#zone-name")).toBeVisible();
    // a new safe zone: healing off (opt-in), enemies kept off; the tile does not claim healing
    await expect(form.getByTestId("zone-safe-heal").getByRole("switch")).not.toBeChecked();
    await expect(form.getByTestId("zone-safe-calm").getByRole("switch")).toBeChecked();
    await expect(safe).toContainText("No PvP. Enemies leave players inside alone.");
    await expect(form.getByRole("slider", { name: "Radius in metres, 1 to 2000" })).toBeVisible();
    // a preset has no refusals, kinds, base or owners to set
    await expect(form.getByRole("checkbox")).toHaveCount(0);
    await expect(form.getByRole("radiogroup", { name: "PvP", exact: true })).toHaveCount(0);
    await expect(form.getByText("Owners, who may do everything inside")).toHaveCount(0);
    await form.locator("#zone-name").fill("Haven");
    for (const [k, v] of [["x", "3600"], ["y", "50"], ["z", "3600"]]) await form.getByRole("textbox", { name: k, exact: true }).fill(v);
    await form.getByRole("button", { name: "Add zone" }).click();
    await expect(page.getByText("Added Haven")).toBeVisible();
    await expect(page.getByRole("dialog")).toHaveCount(0);  // no "A zone without owners?"
    expect(sent(kap.frames, "zones_add")[0]).toEqual({ name: "Haven", x: 3600, y: 50, z: 3600, radius: 30, deny: [], owners: [], allowAdmins: true, kinds: null, pvp: "safe", base: null, heal: null, calm: true });
    // the table says what the zone is
    const row = page.getByRole("row", { name: /Haven/ });
    await expect(row).toContainText("Safe zone");
    await expect(row).not.toContainText("Heals");
    await expect(row).toContainText("Calm");
    await expect(row).toContainText("Nothing");
    // the form is the tiles again
    await expect(form.locator("#zone-name")).toHaveCount(0);

    await pvp.click();
    await form.locator("#zone-name").fill("Duel ring");
    await form.getByRole("button", { name: "Where Brannoc stands" }).click();
    await form.getByRole("button", { name: "Add zone" }).click();
    await expect(page.getByText("Added Duel ring")).toBeVisible();
    // where a player stands gives a preset its centre, not an owner
    expect(sent(kap.frames, "zones_add")[1]).toMatchObject({ name: "Duel ring", deny: [], owners: [], pvp: "arena", heal: null, calm: false });
    await expect(page.getByRole("row", { name: /Duel ring/ })).toContainText("PvP zone");
  });

  test("Custom is the full form, with the effects among its fields; a zone that refuses something still asks about owners", async ({ page }) => {
    const kap = await kilnwarden(page, "zones");
    const form = page.locator("form", { has: page.getByText("Add a zone", { exact: true }) });
    await form.getByTestId("zone-kind-advanced").click(LOAD);
    await expect(form.getByRole("radiogroup", { name: "PvP", exact: true }).getByRole("radio", { name: "PvP zone" })).toBeVisible();
    await expect(form.getByRole("checkbox", { name: "Build", exact: true })).toBeChecked();
    await expect(form.getByRole("checkbox", { name: "Move items" })).toBeVisible();
    const fx = form.locator(".k-field", { hasText: "For players inside" });
    await expect(fx.getByRole("switch", { name: "Heal players inside" })).not.toBeChecked();
    await fx.getByText("Heal players inside").click();
    // the rate: the preset's 4 % to start with, 1 to 25
    const rate = fx.getByRole("textbox", { name: "Health regained every 2 s" });
    await expect(rate).toHaveValue("4");
    await fx.getByRole("button", { name: "More: Health regained every 2 s" }).click();
    await expect(rate).toHaveValue("5");
    await fx.getByText("Enemies leave players alone").click();
    await form.locator("#zone-name").fill("Sanctum");
    for (const [k, v] of [["x", "3100"], ["y", "50"], ["z", "2100"]]) await form.getByRole("textbox", { name: k, exact: true }).fill(v);
    await form.getByRole("button", { name: "Add zone" }).click();
    await page.getByRole("dialog", { name: "A zone without owners?" }).getByRole("button", { name: "Add anyway" }).click();
    await expect(page.getByText("Added Sanctum")).toBeVisible();
    expect(sent(kap.frames, "zones_add")[0]).toMatchObject({ name: "Sanctum", deny: ["build", "break", "terraform", "interact", "loot"], pvp: null, heal: 5, calm: true, kinds: null, base: null });
    await expect(page.getByRole("row", { name: /Sanctum/ })).toContainText("Heals 5 %");
  });

  test("changing a zone: a preset opens on its tile with its switches as saved; any other zone opens as the full form, without the tiles", async ({ page }) => {
    const kap = await kilnwarden(page, "zones", (w) => { kindsOfZones(w); w.run("zones_add", { name: "Spring", ...AT, radius: 25.5, deny: [], pvp: "safe", heal: 10 }); });
    await page.getByRole("row", { name: /Spring/ }).click(LOAD);
    const form = page.locator("form", { has: page.getByText("Change Spring", { exact: true }) });
    await expect(form.getByTestId("zone-kind-safe")).toHaveAttribute("aria-checked", "true");
    // its own rate, not the preset's; calm as saved (off)
    await expect(form.getByTestId("zone-safe-heal")).toContainText("10 % of their health every 2 s");
    await expect(form.getByTestId("zone-safe-heal").getByRole("switch")).toBeChecked();
    await expect(form.getByTestId("zone-safe-calm").getByRole("switch")).not.toBeChecked();
    // the radius box takes whole metres: it shows the zone's 25.5 m as 26, and is not marked wrong
    const radius = form.getByRole("textbox", { name: "Radius in metres, 1 to 2000" });
    await expect(radius).toHaveValue("26");
    await expect(radius).not.toHaveAttribute("aria-invalid", "true");
    await form.getByTestId("zone-safe-calm").click();
    await form.getByRole("button", { name: "Save zone" }).click();
    await expect(page.getByText("Saved Spring")).toBeVisible();
    // what the form did not change goes back as it was: the radius too (the map takes 25.5 m; it is not rounded to 26)
    expect(sent(kap.frames, "zones_add")[0]).toMatchObject({ name: "Spring", x: AT.x, y: AT.y, z: AT.z, radius: 25.5, deny: [], owners: [], pvp: "safe", heal: 10, calm: true });
    // a radius that is changed is sent as it was set
    await page.getByRole("row", { name: /Spring/ }).click();
    await radius.fill("40");
    await radius.blur();
    await form.getByRole("button", { name: "Save zone" }).click();
    await expect.poll(() => sent(kap.frames, "zones_add")[1]).toMatchObject({ name: "Spring", radius: 40, calm: true });

    // a zone that refuses something (or follows a base, has owners): the full form, no tiles to turn it into a preset
    await page.getByRole("row", { name: /Hall grounds/ }).click();
    const full = page.locator("form", { has: page.getByText("Change Hall grounds", { exact: true }) });
    await expect(full.locator("#zone-name")).toHaveValue("Hall grounds");
    await expect(full.getByRole("radiogroup", { name: "Kind of zone" })).toHaveCount(0);
    await expect(full.getByRole("radiogroup", { name: "PvP", exact: true }).getByRole("radio", { name: "Safe zone" })).toHaveAttribute("aria-checked", "true");
    await expect(full.getByRole("checkbox", { name: "Enemy spawns" })).toBeChecked();
    await expect(page.getByRole("row", { name: /Hall grounds/ })).toContainText("Follows a base");
    await full.getByRole("button", { name: "Cancel" }).click();
    await expect(page.getByTestId("zone-kind-pvp")).toBeVisible();
  });

  test("healing is opt-in only for a NEW safe zone: a changed safe zone keeps its own switches, through another kind and back; the tile never claims healing while it is off", async ({ page }) => {
    const kap = await kilnwarden(page, "zones", (w) => {
      kindsOfZones(w);
      w.run("zones_add", { name: "Spring", ...AT, radius: 30, deny: [], pvp: "safe", heal: 10, calm: true });
      w.run("zones_add", { name: "Quiet", x: 3200, y: 50, z: 2200, radius: 30, deny: [], pvp: "safe" });
    });
    // an existing zone that heals opens with its heal switch on, at its own rate, and the tile says it heals
    await page.getByRole("row", { name: /Spring/ }).click(LOAD);
    const form = page.locator("form", { has: page.getByText("Change Spring", { exact: true }) });
    const safe = form.getByTestId("zone-kind-safe"), heal = form.getByTestId("zone-safe-heal");
    await expect(safe).toHaveAttribute("aria-checked", "true");
    await expect(heal.getByRole("switch")).toBeChecked();
    await expect(heal).toContainText("10 % of their health every 2 s");
    await expect(safe).toContainText("No PvP. Heals players inside; enemies leave them alone.");
    // another kind, then Safe zone again: its own switches, not the new zone's start
    await form.getByTestId("zone-kind-pvp").click();
    await safe.click();
    await expect(heal.getByRole("switch")).toBeChecked();
    await expect(heal).toContainText("10 % of their health every 2 s");
    await expect(form.getByTestId("zone-safe-calm").getByRole("switch")).toBeChecked();
    // its heal switch off: the tile no longer says it heals
    await heal.click();
    await expect(heal.getByRole("switch")).not.toBeChecked();
    await expect(safe).toContainText("No PvP. Enemies leave players inside alone.");
    await expect(safe).not.toContainText("Heals");
    await heal.click();
    await form.getByRole("button", { name: "Save zone" }).click();
    await expect(page.getByText("Saved Spring")).toBeVisible();
    expect(sent(kap.frames, "zones_add")[0]).toMatchObject({ name: "Spring", pvp: "safe", heal: 10, calm: true });

    // an existing safe zone that neither heals nor keeps enemies off stays so, through another kind and back
    await page.getByRole("row", { name: /Quiet/ }).click();
    const quiet = page.locator("form", { has: page.getByText("Change Quiet", { exact: true }) });
    await expect(quiet.getByTestId("zone-safe-heal").getByRole("switch")).not.toBeChecked();
    await expect(quiet.getByTestId("zone-safe-calm").getByRole("switch")).not.toBeChecked();
    await expect(quiet.getByTestId("zone-kind-safe")).toContainText("No PvP: players cannot hurt each other here.");
    await quiet.getByTestId("zone-kind-pvp").click();
    await quiet.getByTestId("zone-kind-safe").click();
    await expect(quiet.getByTestId("zone-safe-heal").getByRole("switch")).not.toBeChecked();
    await expect(quiet.getByTestId("zone-safe-calm").getByRole("switch")).not.toBeChecked();
    await quiet.getByRole("button", { name: "Save zone" }).click();
    await expect(page.getByText("Saved Quiet")).toBeVisible();
    expect(sent(kap.frames, "zones_add")[1]).toMatchObject({ name: "Quiet", pvp: "safe", heal: null, calm: false });

    // after a zone that heals, a new one starts without healing again
    await page.getByRole("row", { name: /Spring/ }).click();
    await form.getByRole("button", { name: "Cancel" }).click();
    const add = page.locator("form", { has: page.getByText("Add a zone", { exact: true }) });
    await expect(add.getByTestId("zone-kind-safe")).toContainText("No PvP. Enemies leave players inside alone.");
    await add.getByTestId("zone-kind-safe").click();
    await expect(add.getByTestId("zone-safe-heal").getByRole("switch")).not.toBeChecked();
    await expect(add.getByTestId("zone-safe-calm").getByRole("switch")).toBeChecked();
    // and the zone that heals still heals in the table
    await expect(page.getByRole("row", { name: /Spring/ })).toContainText("Heals 10 %");
  });

  test("a calm zone on a server where calm cannot work says so: its badge, the page's status line and the tile", async ({ page }) => {
    await kilnwarden(page, "zones", (w) => { kindsOfZones(w); w.calmOff = "combat.shelter is not available"; });
    const row = page.getByRole("row", { name: /Haven/ });
    await expect(row).toContainText("Calm (not working)", LOAD);
    await expect(row.locator(".k-badge", { hasText: "Calm (not working)" })).toHaveAttribute("title", "Enemies are not kept off here now: combat.shelter is not available");
    await expect(page.locator(".k-banner", { hasText: "Protection status" })).toContainText("Enemies are not kept off here now: combat.shelter is not available");
    await page.getByTestId("zone-kind-safe").click();
    await expect(page.getByTestId("zone-calm-note")).toBeVisible();
  });
});

test.describe("a raid aimed at a calm zone", () => {
  test("is saved, and the notice gives the server's warning until it is closed", async ({ page }) => {
    const kap = await kilnwarden(page, "raids", (w) => {
      kindsOfZones(w);
      w.run("groups_set", { name: "Wolf pack", lines: [{ what: "Enemy_Test_A_Melee", count: 3, loot: "game" }] });
    });
    await page.getByRole("button", { name: "Add raid" }).click(LOAD);
    const form = page.locator(".k-card", { hasText: "New raid" });
    await form.getByRole("textbox").first().fill("Night raid");
    await form.getByLabel("Target").selectOption({ label: "Zone Haven" });
    await form.getByRole("button", { name: "Save" }).click();
    await expect.poll(() => sent(kap.frames, "raids_set")[0]).toMatchObject({ name: "Night raid", zone: "Haven" });
    const notice = page.locator(".k-toast", { hasText: "Night raid" });
    await expect(notice).toContainText("zone 'Haven' is a calm zone: the raid's creatures leave the players inside it alone");
    // a raid on any other zone: the plain notice
    await page.getByRole("button", { name: "Add raid" }).click();
    await form.getByRole("textbox").first().fill("Day raid");
    await form.getByLabel("Target").selectOption({ label: "Zone Duel ring" });
    await form.getByRole("button", { name: "Save" }).click();
    await expect(page.locator(".k-toast", { hasText: "Day raid" })).not.toContainText("calm zone");
  });
});

test.describe("only Kilnwarden", () => {
  const launcherForm = async (page: Page) => {
    // the Zones page: the full form at once, no tiles, no PvP, no effects
    await expect(page.locator("#zone-name")).toBeVisible(LOAD);
    await expect(page.getByRole("checkbox", { name: "Build", exact: true })).toBeChecked();
    await expect(page.getByRole("radiogroup", { name: "Kind of zone" })).toHaveCount(0);
    await expect(page.getByTestId("zone-kind-pvp")).toHaveCount(0);
    await expect(page.getByText("For players inside")).toHaveCount(0);
    await expect(page.getByRole("checkbox", { name: "Move items" })).toHaveCount(0);
  };
  const launcherMap = async (page: Page) => {
    // the map: the checkboxes at once; every zone drawn as it was, a zone's popup as it was
    const menu = await newZoneHere(page);
    await expect(menu.getByRole("checkbox")).toHaveCount(7);
    await expect(menu.getByRole("button", { name: "Add zone" })).toBeVisible();
    await expect(menu.getByRole("button", { name: "Owners…" })).toBeVisible();
    await expect(page.getByTestId("zone-kind-pvp")).toHaveCount(0);
    await expect(page.locator(".ka-zone-pvp, .ka-zone-safe, .ka-zone-plain")).toHaveCount(0);
    await expect(page.locator(".ka-zone span", { hasText: "Spawn village" })).toHaveText("⛉ Spawn village");
  };

  test("the Kiln Launcher's Zones page and map are as they were, though the server serves the effects and PvP", async ({ page }) => {
    await page.goto("/#/servers/lab/admin/zones");
    await launcherForm(page);
    await page.goto("/#/servers/lab/admin/map");
    await launcherMap(page);
  });

  test("a web host that is not Kilnwarden shows neither, and asks for no PvP mode", async ({ page }) => {
    const kap = await kapServer(page);
    await page.goto(HARNESS("zones"));
    await launcherForm(page);
    await page.evaluate(() => { location.hash = "#/servers/lab/admin/map"; });
    await launcherMap(page);
    expect(kap.frames.filter((f) => f.t === "req" && ["pvp_get", "pvp_set", "bases_list"].includes(String(f.op)))).toEqual([]);
  });

  test("a web host that is not Kilnwarden shows a server's PvP and safe zones as any zone: no badges, no kinds' colours or words", async ({ page }) => {
    await kapServer(page, kindsOfZones);
    await page.goto(HARNESS("zones"));
    const haven = page.getByRole("row", { name: /Haven/ });
    await expect(haven).toBeVisible(LOAD);
    await expect(haven.locator(".k-badge")).toHaveCount(0);
    await expect(haven).not.toContainText("Safe zone");
    await page.evaluate(() => { location.hash = "#/servers/lab/admin/map"; });
    const duel = page.locator(".ka-map-lrow", { hasText: "Duel ring" });
    await expect(duel).toContainText("40 m", LOAD);
    await expect(duel).not.toContainText("PvP zone");
    await expect(page.locator(".ka-zone span", { hasText: "Duel ring" })).toHaveText("⛉ Duel ring");
    await expect(page.locator(".ka-zone-pvp, .ka-zone-safe, .ka-zone-plain")).toHaveCount(0);
  });
});
