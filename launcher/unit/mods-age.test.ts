// Mods made before the current game update (mod_age, 0.2.0-dev.32.17): the row's note in plain words, its title with the
// whole sentence and explicit build metadata, beside another note when the row has one, and
// on a game-folder row beside its state. Never a switch, a count or a block.
import { expect, test } from "bun:test";
import type { FoundMod, LibraryEntry, ModAge, ModAgeView, ModKind, Profile, ProfileMod } from "../src/api/commands";
import { emptyMods } from "../src/api/kinds";
import { ageNote, buildRows, countLine, type ModInputs } from "../src/shell/mods";

const hash = (s: string) => `kdh1:${s.padEnd(64, "0").slice(0, 64)}`;
const lib = (kind: ModKind, id: string, name = id, versions = ["1.0.0"]): LibraryEntry => ({
  kind, id, name, versions: versions.map((v) => ({ version: v, hash: hash(id + v), folder: `library/${kind}/${id}/${v}`, imported: "2026-11-01T00:00:00Z", side: "both", clients: "mod",
    size: 1000, source: null, manifestId: null, manifest: null })),
});
const pm = (id: string, enabled = true, version = "1.0.0"): ProfileMod => ({ id, version, hash: hash(id + version), enabled });
const profile = (mods: Partial<Record<ModKind, ProfileMod[]>>): Profile => ({
  format: 1, id: "p", name: "P", created: "", updated: "", generation: 1, notes: "", mods: { ...emptyMods(), ...mods }, dropins: [], dataDir: "shared", server: null,
});
const inputs = (x: Partial<ModInputs>): ModInputs => ({ library: [], profile: null, preview: null, found: [], launch: null, retained: [], xhlHost: null, ...x });
const game: ModAgeView["game"] = { linked: "2026-12-02T16:15:09Z", build: "27093864" };
const aged = (kind: ModKind, id: string, signal: ModAge["signal"], made?: string, version = "1.0.0"): ModAge =>
  ({ kind, id, version, hash: hash(id + version), signal, soft: signal === "files", made });

const SENTENCE = "Built before the current game update. It may not work until its author updates it.";

test("a mod built before the game update says so on its row, with the whole sentence and the dates in its title", () => {
  const library = [lib("native", "altars", "More Flame Altars"), lib("native", "fresh")];
  const age: ModAgeView = { game, mods: [aged("native", "altars", "builds", undefined)] };
  const rows = buildRows(inputs({ library, profile: profile({ native: [pm("altars"), pm("fresh")] }), age }));
  const r = rows.find((x) => x.id === "altars")!;
  expect(r.note).toEqual({ text: "Built before the game update", tone: "warn", title: `${SENTENCE} It was made for older game versions. Game build: 2 Dec 2026 (build 27093864).` });
  expect(r.age).toBe(r.note);
  expect(rows.find((x) => x.id === "fresh")!.note).toBeNull();
  // a note, not a block: the mod stays on and the count says nothing of it
  expect(r.on).toBe(true);
  expect(r.wontRun).toBeNull();
  expect(countLine(rows).text).toBe("2 mods on.");
});

test("only the version the row uses: another version made before the update says nothing", () => {
  const library = [lib("native", "altars", "Altars", ["1.1.0", "1.0.0"])]; // newest first, as the Library lists them
  const age: ModAgeView = { game, mods: [aged("native", "altars", "builds", undefined, "1.0.0")] };
  expect(buildRows(inputs({ library, profile: profile({ native: [pm("altars", true, "1.1.0")] }), age }))[0].note).toBeNull();
  expect(buildRows(inputs({ library, profile: profile({ native: [pm("altars", true, "1.0.0")] }), age }))[0].note?.text).toBe("Built before the game update");
  // a mod the profile does not have: the version Play would add (the newest)
  expect(buildRows(inputs({ library, profile: profile({}), age }))[0].note).toBeNull();
});

test("a date only says likely; build lists and signatures say what they were made for", () => {
  expect(ageNote(aged("greeneye", "zoom-out", "files", "2026-11-20T09:30:00Z"), game)).toEqual({
    text: "Likely built before the game update", tone: "warn",
    title: "Likely built before the current game update. It may not work until its author updates it. Its files are from 20 Nov 2026. Game build: 2 Dec 2026 (build 27093864).",
  });
  expect(ageNote(aged("native", "speed", "builds"), { linked: "2026-12-02T16:15:09Z" }).title)
    .toBe(`${SENTENCE} It was made for older game versions. Game build: 2 Dec 2026.`);
  expect(ageNote(aged("flame", "creative", "sigs", "2026-11-04T11:17:00Z"), game).title)
    .toBe(`${SENTENCE} It was made for the game version of 4 Nov 2026. Game build: 2 Dec 2026 (build 27093864).`);
});

test("a row with another note keeps it and shows the age beside it", () => {
  const library = [lib("native", "altars")];
  const changed = { ...library[0], versions: [{ ...library[0].versions[0], changed: true }] };
  const age: ModAgeView = { game, mods: [aged("native", "altars", "builds", undefined)] };
  const r = buildRows(inputs({ library: [changed], profile: profile({ native: [pm("altars")] }), age }))[0];
  expect(r.note?.text).toBe("Changed on disk");
  expect(r.age?.text).toBe("Built before the game update");
});

test("a mod found in the game folder keeps its state as its note and gets the age beside it", () => {
  const f: FoundMod = { kind: "flame", name: "Creative Mode", id: "better-map", version: "2.0.0", path: "mods/creative", state: "loads", reason: "Greeneye drop-ins are on in this profile." };
  const other: FoundMod = { ...f, name: "Zoom", id: "zoom", path: "greeneye/zoom" };
  const age: ModAgeView = { game, mods: [{ kind: "flame", id: f.path, path: f.path, signal: "sigs", soft: false, made: "2026-10-02T12:00:00Z" }] };
  const rows = buildRows(inputs({ found: [f, other], age }));
  const r = rows.find((x) => x.found?.path === f.path)!;
  expect(r.note?.text).toBe("Loads from the game folder");
  expect(r.age).toMatchObject({ text: "Built before the game update", tone: "warn" });
  expect(rows.find((x) => x.found?.path === other.path)!.age).toBeNull();
});

test("without the game's date or any mod named, rows are as before", () => {
  const library = [lib("native", "altars")];
  const p = profile({ native: [pm("altars")] });
  for (const age of [null, { game: null, mods: [] }, { game, mods: [] }] as (ModAgeView | null)[]) {
    const r = buildRows(inputs({ library, profile: p, age }))[0];
    expect(r.note).toBeNull();
    expect(r.age ?? null).toBeNull();
  }
});

test("artifact dates from a stale age response never warn about portable mods", () => {
  const library = [lib("kiln", "portable"), lib("greeneye", "portable-native")];
  const age: ModAgeView = { game, mods: [aged("kiln", "portable", "built", "2026-11-01T00:00:00Z"), aged("greeneye", "portable-native", "files", "2026-11-01T00:00:00Z")] };
  for (const r of buildRows(inputs({ library, age }))) {
    expect(r.age ?? null).toBeNull();
    expect(r.note).toBeNull();
  }
});
