// Mod icons in the main list (shell/modIcons.tsx; docs/kiln/modding/mod-icons.md): each engine's emblem family (as
// kiln_manage::mod_icons and Kiln.Ui's ModIcons), the bundled emblems, the Library version a row asks the icon of, and the
// row's picture before its own icon is read.   bun test unit/mod-icons.test.tsx
import { expect, test } from "bun:test";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { QueryClient, QueryClientProvider } from "@tanstack/react-query";
import { renderToString } from "react-dom/server";
import { EMBLEMS, ModIcon, emblemOf, iconRef } from "../src/shell/modIcons";
import type { LibraryEntry } from "../src/api/commands";

test("each engine has its emblem family; every other engine (and none) the compass rose", () => {
  const want: [string | null, string][] = [["kiln", "kiln"], ["native", "kiln"], ["plugin", "kiln"], ["shroudforge", "shroudforge"],
    ["eml", "eml"], ["xhl", "xhl"], ["emf", "other"], ["shroudtopia", "other"], ["shroudlink", "other"], ["greeneye", "other"],
    ["set", "other"], ["dllmod", "other"], ["someday", "other"], [null, "other"]];
  for (const [kind, e] of want) expect(emblemOf(kind)).toBe(e as ReturnType<typeof emblemOf>);
});

test("the five emblems are bundled 256 x 256 PNGs", () => {
  expect(Object.keys(EMBLEMS).sort()).toEqual(["eml", "kiln", "other", "shroudforge", "xhl"]);
  for (const name of Object.keys(EMBLEMS)) {
    const b = readFileSync(join(import.meta.dir, "../src/assets/mod-icons", `default-${name}.png`));
    expect([...b.subarray(0, 8)]).toEqual([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a]);
    expect([b.readUInt32BE(16), b.readUInt32BE(20)]).toEqual([256, 256]);
  }
});

const lib: LibraryEntry = {
  kind: "eml", id: "stacks", name: "Bigger Stacks",
  versions: [
    { version: "1.3.0", hash: "kdh1:new", folder: "/l/new", imported: "", side: null, clients: null },
    { version: "1.2.0", hash: "kdh1:old", folder: "/l/old", imported: "", side: null, clients: null },
  ],
} as unknown as LibraryEntry;

test("a row asks the icon of the profile's version, else the Library's newest; none without Library files", () => {
  expect(iconRef("eml", lib, { version: "1.2.0", hash: "kdh1:old" })).toEqual({ kind: "eml", id: "stacks", version: "1.2.0", hash: "kdh1:old" });
  expect(iconRef("eml", lib, null)).toEqual({ kind: "eml", id: "stacks", version: "1.3.0", hash: "kdh1:new" });
  expect(iconRef("eml", lib, { version: "9.9.9", hash: "kdh1:gone" })?.version).toBe("1.3.0");
  expect(iconRef("eml", null, null)).toBeNull();
  expect(iconRef(null, lib, null)).toBeNull();
});

test("until its own icon is read (and for a game-folder mod) a row shows its engine's emblem, hidden from readers", () => {
  const html = (kind: Parameters<typeof ModIcon>[0]["kind"]) => renderToString(
    <QueryClientProvider client={new QueryClient()}><ModIcon kind={kind} entry={null} /></QueryClientProvider>);
  const shroudforge = html("shroudforge");
  expect(shroudforge).toContain('class="k-mod-icon"');
  expect(shroudforge).toContain(`src="${EMBLEMS.shroudforge}"`);
  expect(shroudforge).toContain('data-default="shroudforge"');
  expect(shroudforge).toContain('aria-hidden="true"');
  expect(shroudforge).toContain('alt=""');
  expect(html(null)).toContain(`src="${EMBLEMS.other}"`);
});
