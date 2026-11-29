// The admin pages' value controls (src/admin/pick/controls.tsx) and the pickers' icon source (pick/icons.tsx), as they
// are drawn: a stepper's buttons, range ends and unit; a choice as a segmented control or a select; flag chips; colour
// swatches; an item icon's address and the neutral tile where there is none.   bun test unit/admin-pick-controls.test.tsx
import { afterEach, expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { configureAdmin } from "../src/api/admin";
import { Choice, FlagChips, Stepper, Swatches, SWATCHES } from "../src/admin/pick/controls";
import { ItemIcon, itemIconUrl, itemIconsRoot } from "../src/admin/pick/icons";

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
