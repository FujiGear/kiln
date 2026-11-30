// The admin pages' shared picker (src/admin/pick/EntityPicker.tsx), as it is drawn: the stored id's name with its facts
// (the id only its hover title and description, never a line: owner 2026-11-29), the list (the ARIA combobox pattern: combobox, listbox, groups, options), the raw-id text box and the
// plain text box where the server has no list. Its keys are logic.ts's (unit/admin-pick-logic.test.ts); the keys, the
// focus and a pick in a real page: tests/admin-pickers.spec.ts.   bun test unit/admin-entity-picker.test.tsx
import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { EntityPicker, type EntityPickerProps } from "../src/admin/pick/EntityPicker";
import type { PickOption } from "../src/admin/pick/logic";

const OPTIONS: PickOption[] = [
  { id: "Enemy_Wildlife_Wolf_T2", name: "Wolf", group: "Wildlife", tags: [{ label: "level 5–30" }] },
  { id: "Enemy_Fell_Wispwyvern", name: "Fell Wispwyvern", group: "Enemies", tags: [{ label: "level 25–30" }, { label: "boss", tone: "ember" }] },
  { id: "Enemy_Scavenger_Wolfmaster", name: "Scavenger Tamer", group: "Enemies" },
];
const noop = () => {};
const html = (p: Partial<EntityPickerProps>) =>
  renderToStaticMarkup(<EntityPicker id="what" aria-label="Creature" value="" onChange={noop} options={OPTIONS} placeholder="Search creatures" {...p} />);
const input = (h: string) => h.match(/<input[^>]*>/)![0];
const count = (h: string, re: RegExp) => (h.match(re) ?? []).length;

test("an existing entry shows its name and facts; the stored id is only the box's hover title (its description)", () => {
  const h = html({ value: "Enemy_Fell_Wispwyvern", selected: OPTIONS[1] });
  expect(input(h)).toContain('value="Fell Wispwyvern"');
  expect(input(h)).toContain('title="Enemy_Fell_Wispwyvern"');
  // never a line of its own, nor hidden text (getByText and Ctrl+F would find it, a screen reader would read it beside
  // the title): the id is in the page only as the box's title, which is its accessible description
  expect(h).not.toContain("ka-pick-id");
  expect(h).not.toContain(' hidden=""');
  expect(input(h)).not.toContain("aria-describedby");
  expect(count(h, /Enemy_Fell_Wispwyvern/g)).toBe(1);
  // its facts ride along (level, boss)
  expect(h).toContain("level 25–30");
  expect(h).toContain("boss");
  // nothing chosen: the placeholder, no id line
  const empty = html({});
  expect(input(empty)).toContain('value=""');
  expect(input(empty)).toContain('placeholder="Search creatures"');
  expect(empty).not.toContain("ka-pick-id");
  expect(empty).not.toContain("ka-pick-line");
  expect(input(empty)).not.toContain("aria-describedby");
});

test("an id the list does not have stays as it is and says so (a pasted raw id, an entry of another build)", () => {
  const h = html({ value: "Enemy_New_Variant_T9" });
  expect(input(h)).toContain('value="Enemy_New_Variant_T9"');
  expect(h).toContain("not in this server&#x27;s list");
  // while the list is still loading nobody knows yet
  expect(html({ value: "Enemy_New_Variant_T9", options: [], loading: true })).not.toContain("not in this server");
});

test("the text box is a combobox that owns a listbox: closed until asked", () => {
  const h = html({ value: "Enemy_Wildlife_Wolf_T2", selected: OPTIONS[0] });
  const box = input(h);
  expect(box).toContain('role="combobox"');
  expect(box).toContain('id="what"');
  expect(box).toContain('aria-label="Creature"');
  expect(box).toContain('aria-expanded="false"');
  expect(box).toContain('aria-controls="what-list"');
  expect(box).toContain('aria-autocomplete="list"');
  expect(box).toContain('aria-haspopup="listbox"');
  expect(box).toMatch(/autocomplete="off"/i);
  expect(h).not.toContain('role="listbox"');
});

test("the open list: groups, one option per entry with its name, facts and id, the highlighted one named to the box", () => {
  const h = html({ defaultOpen: true, defaultAt: 1 });
  expect(input(h)).toContain('aria-expanded="true"');
  expect(input(h)).toContain('aria-activedescendant="what-opt-1"');
  expect(h).toMatch(/<div[^>]*id="what-list"[^>]*role="listbox"|<div[^>]*role="listbox"[^>]*id="what-list"/);
  expect(count(h, /role="group"/g)).toBe(2);
  expect(h).toContain('aria-label="Wildlife"');
  expect(h).toContain('aria-label="Enemies"');
  expect(count(h, /role="option"/g)).toBe(3);
  expect(count(h, /aria-selected="true"/g)).toBe(1);
  expect(h).toMatch(/id="what-opt-1"[^>]*aria-selected="true"|aria-selected="true"[^>]*id="what-opt-1"/);
  // an option is not a tab stop: the focus stays in the box
  expect(count(h, /role="option"[^>]*tabindex="-1"|tabindex="-1"[^>]*role="option"/g)).toBe(3);
  expect(h).toContain("Fell Wispwyvern");
  expect(h).toContain("Enemy_Fell_Wispwyvern");
});

test("typing narrows the list and offers the text as a raw id; a list that is cut says how many more", () => {
  const h = html({ defaultOpen: true, defaultText: "wol" });
  expect(count(h, /role="option"/g)).toBe(3);  // Wolf, Scavenger Tamer (its id), and "use as typed"
  expect(h).not.toContain("Fell Wispwyvern");
  expect(h).toContain("Use “wol” as typed (a raw id)");
  // an exact name or id (whatever its case) needs no such row
  expect(html({ defaultOpen: true, defaultText: "wolf" })).not.toContain("as typed");
  expect(html({ defaultOpen: true, defaultText: "enemy_fell_wispwyvern" })).not.toContain("as typed");
  expect(html({ defaultOpen: true, defaultText: "zzz" })).toContain("Nothing matches. Try another word, or paste the id.");
  expect(html({ defaultOpen: true, limit: 2 })).toContain("1 more. Type to narrow the list.");
  // a server search: the options are the answer as it came; too short a text says what it needs
  const server = html({ defaultOpen: true, defaultText: "w", ranked: true, minChars: 2, options: [] });
  expect(server).toContain("Type 2 letters or more to search.");
  expect(html({ defaultOpen: true, defaultText: "wo", ranked: true, minChars: 2, options: [], loading: true })).toContain("Searching…");
  // where a raw id has a shape (a SteamID64, an item number), a text that is not one is not offered as one: Enter or
  // that row would have dropped what was typed without a word
  const steam = (s: string) => (/^\d{17}$/.test(s.trim()) ? s.trim() : null);
  expect(html({ defaultOpen: true, defaultText: "7656119", normalizeRaw: steam })).not.toContain("as typed");
  expect(html({ defaultOpen: true, defaultText: "76561190000000001", normalizeRaw: steam })).toContain("Use “76561190000000001” as typed");
});

test("advanced: every picker has the raw-id box one click away, and the way back", () => {
  const list = html({});
  expect(list).toMatch(/<button[^>]*aria-label="Advanced: paste a raw id"[^>]*>/);
  const raw = html({ defaultRaw: true, value: "478381c5-585f-4264-b373-dbb1ea596eca", rawPlaceholder: "Template name or GUID" });
  expect(input(raw)).not.toContain('role="combobox"');
  expect(input(raw)).toContain('value="478381c5-585f-4264-b373-dbb1ea596eca"');
  expect(input(raw)).toContain('placeholder="Template name or GUID"');
  expect(input(raw)).toContain("k-input-mono");
  expect(input(raw)).toContain('id="what"');
  expect(raw).toMatch(/<button[^>]*aria-label="Back to the list"[^>]*>/);
});

test("no list on this server (an older Kiln.Admin, a role without the op): today's text box, with a hint", () => {
  const h = html({ unavailable: true, value: "Enemy_Wildlife_Wolf_T2", options: [], rawPlaceholder: "Variant id or template name" });
  expect(input(h)).not.toContain('role="combobox"');
  expect(input(h)).toContain('value="Enemy_Wildlife_Wolf_T2"');
  expect(input(h)).toContain('placeholder="Variant id or template name"');
  expect(input(h)).toContain('aria-label="Creature"');
  expect(h).not.toContain('role="listbox"');
  expect(h).not.toContain("Back to the list");
  expect(h).not.toContain("paste a raw id");
  expect(h).toContain("This server doesn&#x27;t offer a list here (an older Kiln.Admin, or your role can&#x27;t read it): type the id.");
  // a picker's own words win
  expect(html({ unavailable: true, unavailableHint: "No creature catalog." })).toContain("No creature catalog.");
});

test("an icon per entry where the picker has one, and a disabled picker takes no input", () => {
  const h = html({ defaultOpen: true, value: "Enemy_Wildlife_Wolf_T2", selected: OPTIONS[0], renderIcon: (o) => <i data-icon={o.id} /> });
  expect(count(h, /data-icon="/g)).toBe(4);  // the chosen one beside the box, and one per row
  expect(input(html({ disabled: true }))).toContain("disabled");
});

test("a row is two lines: the name first and whole, then its facts, muted (no id); the name is never squeezed out", () => {
  const h = html({ defaultOpen: true });
  // the name's own line comes before the facts' line, inside one text column; the facts line holds no id
  expect(h).toMatch(/<span class="ka-pick-text"><span class="ka-pick-name">Wolf<\/span><span class="ka-pick-meta"><span class="ka-pick-tags"><span class="k-badge k-tone-idle">level 5–30<\/span><\/span><\/span><\/span>/);
  expect(h).not.toMatch(/<small[^>]*>Enemy_/);
  // the id: the row's hover title, which is its accessible description (its name is its own text); no hidden copy
  expect(h).toMatch(/<button[^>]*role="option"[^>]*title="Enemy_Wildlife_Wolf_T2"/);
  expect(count(h, /Enemy_Wildlife_Wolf_T2/g)).toBe(1);
  expect(h).not.toContain(' hidden=""');
  expect(h).not.toContain("aria-describedby");
  // a row with no facts and an id that is its name has no second line and no title
  const plain = html({ defaultOpen: true, options: [{ id: "Wolf", name: "Wolf" }] });
  expect(plain).not.toContain("ka-pick-meta");
  expect(plain).not.toContain("aria-describedby=");
  // a fact that is not an id (a node's description) is still the small text
  const note = html({ defaultOpen: true, options: [{ id: "kiln.tp", name: "kiln.tp", sub: "Teleport a player" }] });
  expect(note).toMatch(/<span class="ka-pick-meta"><small>Teleport a player<\/small><\/span>/);
  // the entry that is stored is marked in the list
  const cur = html({ defaultOpen: true, value: "Enemy_Wildlife_Wolf_T2" });
  expect(count(cur, /class="ka-pick-row[^"]* cur"/g)).toBe(1);
  expect(cur).toContain("ka-pick-check");
});

test("a name that is only a guess is drawn as one, in the list and in the box", () => {
  const options: PickOption[] = [{ id: "Material_T2_Ore_Copper", name: "Copper Ore (T2)", guess: true }];
  const h = html({ defaultOpen: true, options, value: "Material_T2_Ore_Copper" });
  expect(h).toMatch(/class="ka-pick-name ka-name-guess" title="[^"]*internal name[^"]*">Copper Ore \(T2\)</);
  expect(input(h)).toContain("ka-name-guess");
  expect(input(h)).toContain('value="Copper Ore (T2)"');
  // the guess note and the debug name share the hover title; the debug name is never drawn
  expect(input(h)).toMatch(/title="[^"]*internal name[^"]*\nMaterial_T2_Ore_Copper"/);
  expect(h).not.toContain(' hidden=""');
  expect(h).not.toContain("ka-pick-id");
});

test("while an answer is on its way the list shows skeleton rows; with nothing to show it says why and what to do", () => {
  const waiting = html({ defaultOpen: true, defaultText: "wo", ranked: true, minChars: 2, options: [], loading: true, renderIcon: () => <i /> });
  expect(count(waiting, /class="ka-pick-skel"/g)).toBe(4);
  expect(count(waiting, /class="ka-pick-skel-tile"/g)).toBe(4);
  expect(waiting).toContain('aria-busy="true"');
  expect(waiting).toMatch(/role="status"[^>]*>Searching…|Searching…<\/div>/);
  // the whole list still loading
  expect(html({ defaultOpen: true, options: [], loading: true })).toContain("Loading the list…");
  // nothing matches what was typed
  const none = html({ defaultOpen: true, defaultText: "zzz" });
  expect(none).toContain("ka-pick-empty");
  expect(none).toContain("No match for “zzz”");
  // nothing to choose from at all, with the picker's own hint
  const empty = html({ defaultOpen: true, options: [], emptyHint: "Players show here once they have been on." });
  expect(empty).toContain("Nothing to choose from yet");
  expect(empty).toContain("Players show here once they have been on.");
  expect(html({ defaultOpen: true, options: [] })).toContain("the # button takes it as it is");
});

test("a closed set (a team, a base, a player in the world) takes no raw id: no # button, no typed row", () => {
  const h = html({ closed: true, defaultOpen: true, defaultText: "enemy_new_variant" });
  expect(h).not.toContain("paste a raw id");
  expect(h).not.toContain("as typed");
  expect(h).toContain("Nothing matches. Try another word.");
  expect(html({ closed: true, defaultRaw: true })).toContain('role="combobox"');
});
