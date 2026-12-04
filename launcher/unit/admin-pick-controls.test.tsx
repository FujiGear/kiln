// The admin pages' value controls (src/admin/pick/controls.tsx) and the pickers' icon source (pick/icons.tsx), as they
// are drawn: a stepper's buttons, range ends and unit; a choice as a segmented control or a select; flag chips; colour
// swatches; an item icon's address and the neutral tile where there is none.   bun test unit/admin-pick-controls.test.tsx
import { afterEach, expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { configureAdmin } from "../src/api/admin";
import { Choice, FlagChips, Stepper, Swatches, SWATCHES } from "../src/admin/pick/controls";
import { CreatureIcon, ItemIcon, Tile, itemIconUrl, itemIconsRoot, tileEdge } from "../src/admin/pick/icons";
import { NamedPicker, PlayerHere, TeamPicker } from "../src/admin/pick/OptionPicker";

const noop = () => {};
const count = (h: string, re: RegExp) => (h.match(re) ?? []).length;
afterEach(() => configureAdmin({ transport: null }));

test("a stepper: the number between a minus and a plus button named after it, with its unit", () => {
  const h = renderToStaticMarkup(<Stepper label="Respawn" value={300} min={10} max={86400} step={10} integer unit="s" onCommit={noop} />);
  expect(h).toMatch(/<span class="ka-stepper" role="group" aria-label="Respawn">/);
  expect(h).toMatch(/<button[^>]*aria-label="Less: Respawn"[^>]*>/);
  expect(h).toMatch(/<button[^>]*aria-label="More: Respawn"[^>]*>/);
  expect(h.match(/<input[^>]*>/)![0]).toContain('value="300"');
  expect(h.match(/<input[^>]*>/)![0]).toContain('aria-label="Respawn"');
  expect(h).toContain('<span class="ka-unit">s</span>');
  expect(h).not.toContain("Back to the game");
  // at an end of the range that button is off
  const low = renderToStaticMarkup(<Stepper label="Count" value={1} min={1} max={20} integer onCommit={noop} />);
  expect(low.match(/<button[^>]*aria-label="Less: Count"[^>]*>/)![0]).toContain("disabled");
  expect(low.match(/<button[^>]*aria-label="More: Count"[^>]*>/)![0]).not.toContain("disabled");
  const high = renderToStaticMarkup(<Stepper label="Count" value={20} min={1} max={20} integer onCommit={noop} />);
  expect(high.match(/<button[^>]*aria-label="More: Count"[^>]*>/)![0]).toContain("disabled");
});

test("a stepper for a factor above 0: the minus button is off where a step would reach 0, the plus has no end", () => {
  const low = renderToStaticMarkup(<Stepper label="Health" value={0.25} above={0} step={0.25} onCommit={noop} />);
  expect(low.match(/<button[^>]*aria-label="Less: Health"[^>]*>/)![0]).toContain("disabled");
  const high = renderToStaticMarkup(<Stepper label="Health" value={500} above={0} step={0.25} onCommit={noop} />);
  expect(high.match(/<button[^>]*aria-label="Less: Health"[^>]*>/)![0]).not.toContain("disabled");
  expect(high.match(/<button[^>]*aria-label="More: Health"[^>]*>/)![0]).not.toContain("disabled");
  expect(high.match(/<input[^>]*>/)![0]).not.toContain("above");
  const level = renderToStaticMarkup(<Stepper label="Level" value={250} min={1} integer onCommit={noop} />);
  expect(level.match(/<button[^>]*aria-label="More: Level"[^>]*>/)![0]).not.toContain("disabled");
});

test("a stepper for an optional value: empty is the game's own, and a set value has a way back to it", () => {
  const empty = renderToStaticMarkup(<Stepper label="Level" value={null} nullable placeholder="game's" min={1} max={100} integer onCommit={noop} />);
  expect(empty.match(/<input[^>]*>/)![0]).toContain('placeholder="game&#x27;s"');
  expect(empty.match(/<input[^>]*>/)![0]).toContain('value=""');
  expect(empty).not.toContain("Back to the game");
  // empty is not a mistake: a screen reader is not told "invalid" (a value out of range still is)
  expect(empty.match(/<input[^>]*>/)![0]).not.toContain("aria-invalid");
  const out = renderToStaticMarkup(<Stepper label="Level" value={150} min={1} max={100} integer onCommit={noop} />);
  expect(out.match(/<input[^>]*>/)![0]).toContain('aria-invalid="true"');
  const set = renderToStaticMarkup(<Stepper label="Level" value={12} nullable placeholder="game's" min={1} max={100} integer onCommit={noop} />);
  expect(set).toMatch(/<button[^>]*aria-label="Back to the game&#x27;s value: Level"[^>]*>/);
});

test("one of a few is a segmented control; more is a select; an unknown value stays, and nothing chosen is nothing on", () => {
  const few = renderToStaticMarkup(<Choice aria-label="Loot" value="none" onChange={noop} options={[{ value: "game", label: "The game's" }, { value: "none", label: "None" }, { value: "labels", label: "A loot table" }]} />);
  expect(few).toContain('role="radiogroup"');
  expect(few).toContain('aria-label="Loot"');
  expect(count(few, /role="radio"/g)).toBe(3);
  expect(few).toMatch(/aria-checked="true"[^>]*>None<|>None</);
  expect(few).not.toContain("<select");
  const many = renderToStaticMarkup(<Choice aria-label="Field" value="b" onChange={noop} options={["a", "b", "c", "d", "e", "f"]} />);
  expect(many).toContain("<select");
  expect(count(many, /<option/g)).toBe(6);
  // a disabled one keeps its shape (a moderator sees the setting, cannot change it)
  const off = renderToStaticMarkup(<Choice value="a" onChange={noop} options={["a", "b"]} disabled />);
  expect(off).toContain('aria-disabled="true"');
  expect(count(off, /<button[^>]*disabled=""/g)).toBe(2);
  const odd = renderToStaticMarkup(<Choice value="Mythic" onChange={noop} options={["Common", "Rare"]} />);
  expect(count(odd, /role="radio"/g)).toBe(3);
  expect(odd).toContain("Mythic");
  // nothing chosen yet: no segment is on, and the first one is the tab stop; a select says "Choose…"
  const none = renderToStaticMarkup(<Choice value="" onChange={noop} options={["Yes", "No"]} />);
  expect(count(none, /aria-checked="true"/g)).toBe(0);
  expect(count(none, /tabindex="0"/g)).toBe(1);
  expect(none).toMatch(/tabindex="0"[^>]*>Yes<|>Yes</);
  expect(renderToStaticMarkup(<Choice value="" onChange={noop} options={["a", "b", "c", "d", "e", "f"]} />)).toContain("Choose…");
  // the choice is one tab stop: the chosen segment
  expect(count(few, /tabindex="0"/g)).toBe(1);
});

test("several of a few are chips that are on or off", () => {
  const h = renderToStaticMarkup(<FlagChips aria-label="Refuses" value={["build", "old"]} onChange={noop} options={[{ value: "build", label: "Build" }, { value: "loot", label: "Loot" }]} />);
  expect(h).toMatch(/<span class="ka-flagchips" role="group" aria-label="Refuses">/);
  expect(count(h, /aria-pressed="true"/g)).toBe(2);   // build, and "old" (not in the set any more: still shown, can be switched off)
  expect(count(h, /aria-pressed="false"/g)).toBe(1);
  expect(h).toContain(">old<");
});

test("a colour is a row of swatches, and any other colour through the browser's picker", () => {
  const h = renderToStaticMarkup(<Swatches aria-label="Colour" value="#3e63dd" onChange={noop} />);
  expect(h).toMatch(/role="radiogroup" aria-label="Colour"/);
  expect(count(h, /role="radio"/g)).toBe(SWATCHES.length);
  expect(count(h, /aria-checked="true"/g)).toBe(1);
  expect(h).toMatch(/aria-checked="true"[^>]*aria-label="#3e63dd"|aria-label="#3e63dd"[^>]*aria-checked="true"/);
  expect(h).toMatch(/<input[^>]*type="color"[^>]*aria-label="Another colour"|<input[^>]*aria-label="Another colour"[^>]*type="color"/);
  // a colour that is none of the swatches: none is checked, the custom one carries it
  const custom = renderToStaticMarkup(<Swatches value="#123456" onChange={noop} />);
  expect(count(custom, /aria-checked="true"/g)).toBe(0);
  expect(custom).toMatch(/ka-swatch-custom on/);
  expect(custom).toMatch(/<input[^>]*value="#123456"/);
});

test("item icons come from the host's game art by debug name; a mod's item through the overlay", () => {
  const root = "kiln-asset://localhost/editor/";
  expect(itemIconUrl(root, "Weapon_Sword_T2")).toBe("kiln-asset://localhost/editor/icons/Weapon_Sword_T2_icon.webp");
  expect(itemIconUrl(root, "Kiln_Sample_FrostShard", { Kiln_Sample_FrostShard: "modded/icons/frost.webp" })).toBe("kiln-asset://localhost/editor/modded/icons/frost.webp");
  // never a path out of the art folder
  expect(itemIconUrl(root, "../secret")).toBeNull();
  expect(itemIconUrl(root, "a/b")).toBeNull();
  expect(itemIconUrl(root, "")).toBeNull();
  expect(itemIconUrl(root, "X", { X: "../../etc/passwd" })).toBe("kiln-asset://localhost/editor/icons/X_icon.webp");
  expect(itemIconUrl(root, "X", { X: "/abs.webp" })).toBe("kiln-asset://localhost/editor/icons/X_icon.webp");
});

test("a host without game art (Kilnwarden on a rented server, no host at all) shows the neutral tile and asks for nothing", () => {
  expect(itemIconsRoot()).toBeNull();
  const tile = renderToStaticMarkup(<ItemIcon name="Weapon_Sword_T2" />);
  expect(tile).toContain("ka-icon-none");
  expect(tile).not.toContain("<img");
  configureAdmin({ transport: null, host: { kind: "kilnwarden" } });
  expect(itemIconsRoot()).toBeNull();
  // the launcher's host names its art folder
  configureAdmin({ transport: null, host: { itemIconsRoot: () => "kiln-asset://localhost/editor" } });
  expect(itemIconsRoot()).toBe("kiln-asset://localhost/editor/");
  // an entry without a debug name has no picture
  expect(renderToStaticMarkup(<ItemIcon name={null} />)).toContain("ka-icon-none");
});

test("the swatches are a grid with even rows: the last one never stands alone on a row", () => {
  // the ten team colours and "another colour": six and five
  expect(renderToStaticMarkup(<Swatches value="#3e63dd" onChange={() => {}} />)).toContain("grid-template-columns:repeat(6, 28px)");
  // seven: four and three; thirteen: five, five and three
  expect(renderToStaticMarkup(<Swatches value="#111111" onChange={() => {}} colors={SWATCHES.slice(0, 6)} />)).toContain("repeat(4, 28px)");
  expect(renderToStaticMarkup(<Swatches value="#111111" onChange={() => {}} colors={[...SWATCHES, "#000001", "#000002"]} />)).toContain("repeat(5, 28px)");
});

test("an entry's tile: the kind's glyph where there is no picture, the edge in the rarity's colour", () => {
  const sword = renderToStaticMarkup(<ItemIcon name="Weapon_Sword_T2" rarity="Rare" category="Weapons" />);
  expect(sword).toMatch(/class="ka-tile ka-edge-rare ka-icon-none"/);
  expect(sword).toContain("<svg");
  expect(sword).toContain("width:38px");
  // a category or a rarity the game added since: the plain item tile
  expect(renderToStaticMarkup(<ItemIcon name="X" rarity="Mythic" category="SiegeEngine" />)).toMatch(/class="ka-tile ka-icon-none"/);
  expect(tileEdge("Legendary")).toBe("legendary");
  expect(tileEdge("9")).toBeUndefined();
  // a glyph per kind of thing: they are not the same drawing
  const glyph = (kind: string) => renderToStaticMarkup(<Tile kind={kind} />).replace(/^.*?<svg/, "<svg");
  expect(new Set(["Weapons", "Equipment", "Tools", "Consumables", "Materials", "recipes", "loot", "drops", "enemy", "wildlife", "villager", "node"].map(glyph)).size).toBe(12);
  // a base (Zones' "Base" picker) has its own glyph: not a creature template's paw, not the plain item box
  expect(glyph("base")).not.toBe(glyph("templates"));
  expect(glyph("base")).not.toBe(glyph("item"));
  // a creature: its kind's glyph, a boss with the boss edge
  expect(renderToStaticMarkup(<CreatureIcon kind="enemy" boss />)).toMatch(/class="ka-tile ka-edge-boss ka-icon-none"/);
  expect(renderToStaticMarkup(<CreatureIcon kind="dragon" />)).toMatch(/class="ka-tile ka-icon-none"/);
});

test("where a native select stood: a team with its colour, a base, a player in the world", () => {
  const teams = [{ id: "t-ember", name: "Ember Guard", color: "#f76b15", members: ["a", "b"] }, { id: "t-tide", name: "Tidewardens", color: "#12a594", members: [] }];
  const none = renderToStaticMarkup(<TeamPicker teams={teams} value={null} onChange={() => {}} none="No team" aria-label="Owner team" />);
  expect(none.match(/<input[^>]*>/)![0]).toContain('value="No team"');
  expect(none.match(/<input[^>]*>/)![0]).toContain('role="combobox"');
  expect(none).not.toContain("<select");
  expect(none).not.toContain("paste a raw id");  // a closed set
  expect(none).not.toContain("ka-pick-id");      // "no team" has no id to show
  const invalid = renderToStaticMarkup(<TeamPicker teams={[{ ...teams[0], color: "linear-gradient(red, blue)" }]} value="t-ember" onChange={() => {}} none="No team" />);
  expect(invalid).not.toContain("linear-gradient");
  const picked = renderToStaticMarkup(<TeamPicker teams={teams} value="t-ember" onChange={() => {}} none="No team" />);
  expect(picked.match(/<input[^>]*>/)![0]).toContain('value="Ember Guard"');
  expect(picked).toMatch(/class="ka-tile ka-team-tile" style="background-color:#f76b15"/);
  expect(picked).toContain("2 member(s)");
  const base = renderToStaticMarkup(<NamedPicker options={[{ id: "b1", name: "Brannoc's hall" }]} value="b1" onChange={() => {}} none="No: a sphere" />);
  expect(base.match(/<input[^>]*>/)![0]).toContain("Brannoc&#x27;s hall");
  // players in the world: a button each (one click), a picker once there are more than fit
  const players = Array.from({ length: 3 }, (_, i) => ({ entity: 4100 + i, name: `Player ${i + 1}`, steamId: `7656119800000010${i}` }));
  const few = renderToStaticMarkup(<PlayerHere players={players} onPick={() => {}} label={(n) => `Where ${n} stands`} caption="or where a player stands:" />);
  expect((few.match(/class="ka-who-btn"/g) ?? []).length).toBe(3);
  expect(few).toContain('aria-label="Where Player 2 stands"');
  expect(few).toContain("or where a player stands:");
  expect(few).not.toContain("<select");
  const many = renderToStaticMarkup(<PlayerHere players={[...players, ...players.map((p) => ({ ...p, entity: p.entity + 10 })), ...players.map((p) => ({ ...p, entity: p.entity + 20 }))]} onPick={() => {}} label={(n) => n} />);
  expect(many).toContain('role="combobox"');
  expect(renderToStaticMarkup(<PlayerHere players={[]} onPick={() => {}} label={(n) => n} />)).toBe("");
});
