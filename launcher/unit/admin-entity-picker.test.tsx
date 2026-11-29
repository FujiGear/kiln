// The admin pages' shared picker (src/admin/pick/EntityPicker.tsx), as it is drawn: the stored id's name with the id in
// small text, the list (the ARIA combobox pattern: combobox, listbox, groups, options), the raw-id text box and the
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

test("an existing entry shows its name, with the stored id in small text", () => {
  const h = html({ value: "Enemy_Fell_Wispwyvern", selected: OPTIONS[1] });
  expect(input(h)).toContain('value="Fell Wispwyvern"');
  expect(h).toMatch(/<span class="ka-pick-id k-mono"[^>]*>Enemy_Fell_Wispwyvern<\/span>/);
  // its facts ride along (level, boss)
  expect(h).toContain("level 25–30");
  expect(h).toContain("boss");
  // nothing chosen: the placeholder, no id line
  const empty = html({});
  expect(input(empty)).toContain('value=""');
  expect(input(empty)).toContain('placeholder="Search creatures"');
  expect(empty).not.toContain("ka-pick-id");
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
