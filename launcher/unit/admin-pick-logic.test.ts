// The admin pickers' pure parts (src/admin/pick/logic.ts): how typing narrows a list, the list's keys, what counts as a
// pasted raw id, and the steppers' arithmetic.   bun test unit/admin-pick-logic.test.ts
import { expect, test } from "bun:test";
import { Settle, exactPick, fold, groupOptions, keyStep, looksLikeId, optionFor, pickOnBlur, rankOptions, stepValue, type PickOption, isExact, placeList, listHost, inView } from "../src/admin/pick/logic";

const o = (id: string, name: string, more: Partial<PickOption> = {}): PickOption => ({ id, name, ...more });
const CREATURES = [
  o("Enemy_Wildlife_Wolf_T2", "Wolf", { group: "Wildlife", keywords: "478381c5-585f-4264-b373-dbb1ea596eca" }),
  o("Enemy_Fell_Wispwyvern", "Fell Wispwyvern", { group: "Enemies" }),
  o("Enemy_Scavenger_Wolfmaster", "Scavenger Tamer", { group: "Enemies" }),
  o("Enemy_Vukah_Brute", "Vukah Brute", { group: "Enemies" }),
  o("Animal_Dog_Wolfhound", "Élan the Hound", { group: "Animals" }),
];

test("typing narrows the list: every word must be in the name, the id or the keywords; names that start with it come first", () => {
  expect(rankOptions(CREATURES, "").map((x) => x.id)).toEqual(CREATURES.map((x) => x.id));
  // the name starts with it, then a word of the name starts with it, then the id has it
  expect(rankOptions(CREATURES, "wolf").map((x) => x.name)).toEqual(["Wolf", "Scavenger Tamer", "Élan the Hound"]);
  expect(rankOptions(CREATURES, "wisp fell").map((x) => x.name)).toEqual(["Fell Wispwyvern"]);
  expect(rankOptions(CREATURES, "brute").map((x) => x.name)).toEqual(["Vukah Brute"]);
  // accents and case do not matter; an id or a GUID pasted whole finds its entry
  expect(rankOptions(CREATURES, "elan").map((x) => x.name)).toEqual(["Élan the Hound"]);
  expect(fold("ÉLAN")).toBe("elan");
  expect(rankOptions(CREATURES, "ENEMY_VUKAH_BRUTE").map((x) => x.name)).toEqual(["Vukah Brute"]);
  expect(rankOptions(CREATURES, "478381c5-585f-4264-b373-dbb1ea596eca").map((x) => x.name)).toEqual(["Wolf"]);
  expect(rankOptions(CREATURES, "dragon")).toEqual([]);
  // one or two letters are looked for in what is shown, not in the keywords: "5f" is not every entry whose GUID has it
  expect(rankOptions(CREATURES, "wolf 5f")).toEqual([]);
  expect(rankOptions(CREATURES, "wolf 585f").map((x) => x.name)).toEqual(["Wolf"]);
});

test("the list is shown in groups, each where its first entry stands, and says how many it left out", () => {
  const g = groupOptions(rankOptions(CREATURES, ""), 4);
  expect(g.groups.map((x) => [x.name, x.options.map((y) => y.name)])).toEqual([
    ["Wildlife", ["Wolf"]],
    ["Enemies", ["Fell Wispwyvern", "Scavenger Tamer", "Vukah Brute"]],
  ]);
  expect(g.more).toBe(1);
  expect(groupOptions([o("a", "A"), o("b", "B")]).groups).toEqual([{ name: "", options: [o("a", "A"), o("b", "B")] }]);
});

test("a stored id finds its entry whatever its case (GUIDs, hex ids)", () => {
  expect(optionFor(CREATURES, "enemy_vukah_brute")?.name).toBe("Vukah Brute");
  expect(optionFor(CREATURES, " Enemy_Vukah_Brute ")?.name).toBe("Vukah Brute");
  expect(optionFor(CREATURES, "")).toBeNull();
  expect(optionFor(CREATURES, "Enemy_Unknown")).toBeNull();
});

test("the keys: arrows open the list and move through it (and around its ends), Enter picks, Esc closes", () => {
  const closed = { open: false, at: -1 };
  // ArrowDown opens on the first entry, ArrowUp on the last
  expect(keyStep(closed, "ArrowDown", 3)).toEqual({ state: { open: true, at: 0 }, action: "none", handled: true });
  expect(keyStep(closed, "ArrowUp", 3)).toEqual({ state: { open: true, at: 2 }, action: "none", handled: true });
  expect(keyStep({ open: true, at: 0 }, "ArrowDown", 3).state.at).toBe(1);
  expect(keyStep({ open: true, at: 2 }, "ArrowDown", 3).state.at).toBe(0);
  expect(keyStep({ open: true, at: 0 }, "ArrowUp", 3).state.at).toBe(2);
  expect(keyStep({ open: true, at: 1 }, "Home", 3).state.at).toBe(0);
  expect(keyStep({ open: true, at: 1 }, "End", 3).state.at).toBe(2);
  // Enter takes the highlighted entry; with none highlighted the text as typed (a raw id)
  expect(keyStep({ open: true, at: 1 }, "Enter", 3)).toEqual({ state: { open: false, at: -1 }, action: "pick", handled: true });
  expect(keyStep({ open: true, at: -1 }, "Enter", 3)).toEqual({ state: { open: false, at: -1 }, action: "typed", handled: true });
  expect(keyStep(closed, "Enter", 3).action).toBe("typed");
  // Esc closes an open list and keeps the key; with the list closed it is the page's (a dialog closes)
  expect(keyStep({ open: true, at: 1 }, "Escape", 3)).toEqual({ state: { open: false, at: -1 }, action: "revert", handled: true });
  expect(keyStep(closed, "Escape", 3)).toEqual({ state: closed, action: "none", handled: false });
  // Tab leaves the field; letters are the input's
  expect(keyStep({ open: true, at: 1 }, "Tab", 3)).toEqual({ state: { open: false, at: -1 }, action: "none", handled: false });
  expect(keyStep({ open: true, at: 1 }, "a", 3)).toEqual({ state: { open: true, at: 1 }, action: "none", handled: false });
  // an empty list: the arrows open it and highlight nothing
  expect(keyStep(closed, "ArrowDown", 0)).toEqual({ state: { open: true, at: -1 }, action: "none", handled: true });
});

test("a pasted raw id is taken as typed; a half-typed name is not", () => {
  for (const id of ["478381c5-585f-4264-b373-dbb1ea596eca", "Enemy_Wildlife_Wolf_T2", "0x138dce9f", "#471823515", "471823515", "76561198000000102", "game:material_t1_wood_logs", "kiln.admin.use"])
    expect(looksLikeId(id)).toBe(true);
  for (const text of ["", "wo", "wolf", "Fell Wispwyvern", "scavenger tamer", "a b_c"]) expect(looksLikeId(text)).toBe(false);
});

test("leaving the box: an exact name or id picks that entry, a raw id stays as typed, anything else goes back", () => {
  expect(pickOnBlur(CREATURES, "vukah brute", "Enemy_Wildlife_Wolf_T2")).toEqual({ kind: "pick", option: CREATURES[3] });
  expect(pickOnBlur(CREATURES, "Enemy_Fell_Wispwyvern", "")).toEqual({ kind: "pick", option: CREATURES[1] });
  expect(pickOnBlur(CREATURES, "Enemy_New_Variant_T9", "Enemy_Wildlife_Wolf_T2")).toEqual({ kind: "raw", id: "Enemy_New_Variant_T9" });
  expect(pickOnBlur(CREATURES, "wol", "Enemy_Wildlife_Wolf_T2")).toEqual({ kind: "revert" });
  // emptied: nothing is chosen any more
  expect(pickOnBlur(CREATURES, "  ", "Enemy_Wildlife_Wolf_T2")).toEqual({ kind: "clear" });
  expect(pickOnBlur(CREATURES, "", "")).toEqual({ kind: "revert" });
  // unchanged text (the stored entry's own name) changes nothing
  expect(pickOnBlur(CREATURES, "Wolf", "Enemy_Wildlife_Wolf_T2")).toEqual({ kind: "revert" });
});

test("a shared player name requires choosing a row, while either SteamID selects that player", () => {
  const players = [{ id: "76561198000000001", name: "Maren" }, { id: "76561198000000002", name: "Maren" }];
  expect(exactPick(players, "maren")).toBe("ambiguous");
  expect(exactPick(players, players[1].id)).toBe(players[1]);
  expect(pickOnBlur(players, "maren", "")).toEqual({ kind: "revert" });
});

test("a stepper's buttons: one step inside the range, whole numbers kept whole, no float dust", () => {
  expect(stepValue(3, 1, { min: 1, max: 20 })).toBe(4);
  expect(stepValue(20, 1, { min: 1, max: 20 })).toBe(20);
  expect(stepValue(1, -1, { min: 1, max: 20 })).toBe(1);
  expect(stepValue(0.3, 1, { step: 0.1 })).toBe(0.4);
  expect(stepValue(1, -1, { step: 0.25, min: 0.25, max: 10 })).toBe(0.75);
  expect(stepValue(0.25, -1, { step: 0.25, min: 0.25, max: 10 })).toBe(0.25);
  // from "the game's value" (nothing set): the start, else the lower end, else 0; a step down from nothing starts there too
  expect(stepValue(null, 1, { min: 1, max: 100, start: 10 })).toBe(10);
  expect(stepValue(null, 1, { min: 15, max: 1440, step: 15 })).toBe(15);
  expect(stepValue(null, -1, {})).toBe(0);
  // a value off the grid snaps to the next step in that direction
  expect(stepValue(17, 1, { step: 15, min: 15, max: 1440 })).toBe(30);
  expect(stepValue(17, -1, { step: 15, min: 15, max: 1440 })).toBe(15);
  expect(stepValue(2.5, 1, { integer: true })).toBe(3);
  // the grid is the step's multiples, not counted from a lower end the step does not divide: a respawn of 300 s steps
  // to 330 (its range starts at 10), a scan radius of 60 m to 70 (its range starts at 1)
  expect(stepValue(300, 1, { step: 30, min: 10, max: 86400, integer: true })).toBe(330);
  expect(stepValue(300, -1, { step: 30, min: 10, max: 86400, integer: true })).toBe(270);
  expect(stepValue(60, 1, { step: 10, min: 1, max: 2000, integer: true })).toBe(70);
  expect(stepValue(10, 1, { step: 30, min: 10, max: 86400 })).toBe(30);
  expect(stepValue(30, -1, { step: 30, min: 10, max: 86400 })).toBe(10);
  expect(stepValue(1.05, 1, { step: 0.1, min: -10, max: 10 })).toBe(1.1);
});

test("a stepper for a factor above 0 never steps onto 0 or below, and has no upper end unless given one", () => {
  const factor = { above: 0, step: 0.25, start: 1 };
  expect(stepValue(0.5, -1, factor)).toBe(0.25);
  expect(stepValue(0.25, -1, factor)).toBe(0.25);
  expect(stepValue(0.1, -1, factor)).toBe(0.1);
  expect(stepValue(0.1, 1, factor)).toBe(0.25);
  expect(stepValue(100, 1, factor)).toBe(100.25);
  expect(stepValue(null, -1, factor)).toBe(1);
  expect(stepValue(null, 1, { above: 0, step: 0.1 })).toBe(0.1);
  expect(stepValue(5000, 1, { min: 1, integer: true })).toBe(5001);
});

const sleep = (ms: number) => new Promise((r) => setTimeout(r, ms));

test("reverting an in-flight edit still sends the last value before the query refetches", async () => {
  const sent: number[] = [];
  let release!: () => void;
  const s = new Settle<number>({
    ms: 450, current: () => 5, same: (a, b) => a === b,
    send: (v) => { sent.push(v); return new Promise<void>((resolve) => { release = resolve; }); },
  });
  s.change(6);
  s.flush();
  s.change(5);
  s.flush();
  expect(sent).toEqual([6]);
  release();
  await sleep(0);
  expect(sent).toEqual([6, 5]);
  release();
});

test("a value applied as it is changed (Content, Game data): one call once the changes stop, one call at a time", async () => {
  let server = 5;
  const sent: number[] = [];
  let idle = 0;
  let release: (() => void) | null = null;
  const s = new Settle<number>({
    ms: 30, current: () => server, same: (a, b) => a === b, idle: () => { idle++; },
    send: (v) => { sent.push(v); return new Promise<void>((r) => { release = () => { server = v; r(); }; }); },
  });
  // ten presses of a stepper's plus are one call, with the last value
  for (let v = 6; v <= 15; v++) s.change(v);
  await sleep(10);
  expect(sent).toEqual([]);
  await sleep(40);
  expect(sent).toEqual([15]);
  // a change while that call is on its way waits for it, then goes alone, and only the newest one
  s.change(16);
  s.change(17);
  await sleep(50);
  expect(sent).toEqual([15]);
  release!();
  await sleep(5);
  expect(sent).toEqual([15, 17]);
  release!();
  await sleep(5);
  expect(idle).toBe(1);
  // there and back again before it settles: nothing to send
  s.change(18);
  s.change(17);
  await sleep(50);
  expect(sent).toEqual([15, 17]);
  expect(idle).toBe(2);
  // leaving the control sends what waits at once
  s.change(20);
  s.flush();
  expect(sent).toEqual([15, 17, 20]);
  release!();
  await sleep(5);
  // a call that fails ends as well (the page shows its error; the control shows the server's value again)
  const f = new Settle<number>({ ms: 5, current: () => 0, same: (a, b) => a === b, idle: () => { idle++; }, send: () => Promise.reject(new Error("no")) });
  f.change(1);
  await sleep(20);
  expect(idle).toBe(4);
});

// ---------------------------------------------------------------- where the open list goes

test("the list hangs under its box, at least as wide as a readable row, and stays inside the window", () => {
  const view = { width: 1440, height: 900 };
  // a wide box: the list is as wide as the box
  expect(placeList({ left: 100, top: 200, right: 700, bottom: 236 }, view)).toEqual({ sheet: false, above: false, left: 100, width: 600, top: 240, maxHeight: 360 });
  // a narrow box (Give item's 300 px aside, a 230 px column): the list is wider than its box, from the box's left edge
  expect(placeList({ left: 100, top: 200, right: 330, bottom: 236 }, view)).toMatchObject({ left: 100, width: 360, top: 240 });
  // at the window's right edge it moves left to stay inside
  expect(placeList({ left: 1140, top: 200, right: 1400, bottom: 236 }, view)).toMatchObject({ left: 1072, width: 360 });
  // little room below, more above: it opens upwards, from the box's top
  expect(placeList({ left: 100, top: 700, right: 400, bottom: 736 }, view)).toMatchObject({ above: true, bottom: 204, maxHeight: 360 });
  // room below wins when both are small; the list is then only as tall as fits
  expect(placeList({ left: 100, top: 100, right: 400, bottom: 136 }, { width: 800, height: 300 })).toMatchObject({ above: false, top: 140, maxHeight: 152 });
});

test("on a phone the list is a sheet: the window's width, from under the box to the window's foot", () => {
  const p = placeList({ left: 16, top: 120, right: 330, bottom: 156 }, { width: 390, height: 844 });
  expect(p).toEqual({ sheet: true, above: false, left: 0, width: 390, top: 162, maxHeight: 682 });
  // the box at the foot of the page (nothing to scroll): the sheet stands above it
  const low = placeList({ left: 16, top: 700, right: 330, bottom: 736 }, { width: 390, height: 844 });
  expect(low).toMatchObject({ sheet: true, above: true, left: 0, width: 390, bottom: 150 });
  expect(low.maxHeight).toBe(686);
  // a window a little wider than a phone is no sheet
  expect(placeList({ left: 16, top: 120, right: 330, bottom: 156 }, { width: 700, height: 844 }).sheet).toBe(false);
});

test("in a modal dialog the list is drawn inside the dialog, not on the body: screen readers keep to an open aria-modal dialog", () => {
  type N = { parentNode: N | null; getAttribute?: (k: string) => string | null; tag: string };
  const el = (tag: string, parentNode: N | null, attrs: Record<string, string> = {}): N => ({ tag, parentNode, getAttribute: (k) => attrs[k] ?? null });
  const doc: N = { tag: "#document", parentNode: null };
  const body = el("body", doc);
  const dialog = el("dialog", body, { role: "dialog", "aria-modal": "true" });
  const form = el("form", el("div", dialog));
  const box = el("div", form);
  expect(listHost(box)?.tag).toBe("dialog");
  // a picker on a page (no modal dialog around it): the body
  expect(listHost(el("div", el("main", body)))).toBeNull();
  // a dialog that is not modal does not hide the rest of the page: the body
  expect(listHost(el("div", el("section", body, { role: "dialog", "aria-modal": "false" })))).toBeNull();
  expect(listHost(null)).toBeNull();
});

test("a list is drawn only while its box can be seen: a box scrolled out of its scroll box (or the window) hides it", () => {
  const clip = { left: 0, top: 60, right: 1200, bottom: 900 };
  // in view, and partly in view
  expect(inView({ left: 100, top: 200, right: 400, bottom: 236 }, [clip])).toBe(true);
  expect(inView({ left: 100, top: 40, right: 400, bottom: 76 }, [clip])).toBe(true);
  // scrolled up under the page's head, or down past its foot
  expect(inView({ left: 100, top: 10, right: 400, bottom: 46 }, [clip])).toBe(false);
  expect(inView({ left: 100, top: 910, right: 400, bottom: 946 }, [clip])).toBe(false);
  // every scroll box counts: the inner one cuts it off although the window still shows it
  expect(inView({ left: 100, top: 200, right: 400, bottom: 236 }, [clip, { left: 0, top: 300, right: 1200, bottom: 700 }])).toBe(false);
  // nothing that clips: in view
  expect(inView({ left: 100, top: 200, right: 400, bottom: 236 }, [])).toBe(true);
});

// ---------------------------------------------------------------- an entry also goes by its debug name

test("an entry is still found, and picked, by the debug name or id it also goes by, though that is never its name", () => {
  // the name players see leads; the debug name and the registry id are what an admin may paste
  const entries: PickOption[] = [
    o("drops/Drop_Wolf", "Wolf drops", { aliases: ["Drop_Wolf", "0xb7518750"] }),
    o("items/Material_T2_Ore_Copper", "Copper Ore", { aliases: ["Material_T2_Ore_Copper", "0x00000005"] }),
  ];
  expect(exactPick(entries, "Drop_Wolf")).toBe(entries[0]);
  expect(exactPick(entries, "drop_wolf")).toBe(entries[0]);
  expect(exactPick(entries, "0x00000005")).toBe(entries[1]);
  expect(exactPick(entries, "Copper Ore")).toBe(entries[1]);
  expect(exactPick(entries, "Material_T2")).toBeNull();
  // leaving the box with a pasted debug name is that entry, not a raw id of its own
  expect(pickOnBlur(entries, "Material_T2_Ore_Copper", "")).toEqual({ kind: "pick", option: entries[1] });
  // what two entries go by is nobody's alone
  const twins: PickOption[] = [o("a", "A", { aliases: ["same"] }), o("b", "B", { aliases: ["same"] })];
  expect(exactPick(twins, "same")).toBe("ambiguous");
  expect(isExact(entries, "Drop_Wolf")).toBe(true);
  expect(isExact(entries, "wolf drops")).toBe(true);
  expect(isExact(entries, "drops/drop_wolf")).toBe(true);
  expect(isExact(entries, "Drop_W")).toBe(false);
});
