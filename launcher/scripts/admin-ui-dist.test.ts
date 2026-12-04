// scripts/admin-ui-dist.ts, the check at the end of `bun run build:admin-ui`: a built @kiln/admin-ui that bundles a
// launcher-only module fails, whether or not anything of Tauri comes with it, and so does one with an undeclared
// package or a chunk the check cannot read. Fake builds (a bundle, its source map, the styles, the entry's declarations).
// Imports are real statements only (scripts/module-specifiers.ts): a comment or string saying `from "x"` imports nothing.
import { afterAll, describe, expect, test } from "bun:test";
import { existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join, relative, resolve } from "node:path";
import { bundleSpecifiers, declarationSpecifiers, dropSideEffectImports } from "./module-specifiers";

const LAUNCHER = resolve(import.meta.dir, "..");
const SCRIPT = join(LAUNCHER, "scripts", "admin-ui-dist.ts");
const made: string[] = [];
afterAll(() => { for (const d of made) rmSync(d, { recursive: true, force: true }); });

const BUNDLE = 'import { jsx } from "react/jsx-runtime";\nimport { create } from "zustand";\nexport const x = [jsx, create];\n';
/** a source map naming `sources` (launcher-relative) the way vite writes them: relative to the dist folder */
const mapOf = (dist: string, sources: string[]) => JSON.stringify({ version: 3, sources: sources.map((s) => relative(dist, join(LAUNCHER, s))), mappings: "" });

function build(sources: string[], files: Record<string, string | ((dist: string) => string)> = {}) {
  const dist = mkdtempSync(join(tmpdir(), "kiln-admin-ui-dist-"));
  made.push(dist);
  mkdirSync(join(dist, "types", "admin"), { recursive: true });
  writeFileSync(join(dist, "admin-ui.js"), BUNDLE);
  writeFileSync(join(dist, "admin-ui.js.map"), mapOf(dist, sources));
  writeFileSync(join(dist, "admin-ui.css"), "");
  writeFileSync(join(dist, "types", "admin", "web.d.ts"), "export declare const x: unknown[];\n");
  for (const [name, text] of Object.entries(files)) writeFileSync(join(dist, name), typeof text === "function" ? text(dist) : text);
  const p = Bun.spawnSync([process.execPath, SCRIPT, dist], { stdout: "pipe", stderr: "pipe" });
  return { code: p.exitCode, out: p.stdout.toString() + p.stderr.toString(), dist };
}

const OWN = ["src/admin/index.tsx", "src/admin/pages/AdminSavesPage.tsx", "src/api/admin.ts", "src/api/adminWs.ts", "src/shell/serverNav.ts", "src/ui/Modal.tsx", "src/i18n/en.json"];

describe("admin-ui-dist", () => {
  test("a bundle of the package's own modules passes", () => {
    const r = build([...OWN, "\0vite/preload-helper.js"]);
    expect(r.out).toContain("@kiln/admin-ui: ok");
    expect(r.code).toBe(0);
  });

  // none of these brings Tauri along: only the source map shows them
  for (const leak of ["src/admin/mock/index.ts", "src/admin/mock/world.ts", "src/api/mock.ts", "src/api/fallback.ts", "src/components/LanguageSettings.tsx", "src/shell/nav.ts", "src/pages/servers/listSay.ts", "src/admin/harness/main.tsx"]) {
    test(`a bundled launcher-only module fails: ${leak}`, () => {
      const r = build([...OWN, leak]);
      expect(r.code).toBe(1);
      expect(r.out).toContain(`admin-ui.js bundles ${leak}`);
    });
  }

  test("a bundled package must be one the package declares", () => {
    expect(build([...OWN, "node_modules/zustand/esm/index.mjs", "node_modules/@tanstack/react-virtual/dist/esm/index.js"]).code).toBe(0);
    const r = build([...OWN, "node_modules/marked/lib/marked.esm.js", "node_modules/@scope/thing/index.js"]);
    expect(r.code).toBe(1);
    expect(r.out).toContain("admin-ui.js bundles marked, which packages/admin-ui/package.json does not declare");
    expect(r.out).toContain("admin-ui.js bundles @scope/thing,");
  });

  test("a chunk split off the bundle is checked like the bundle, and one without a source map fails", () => {
    const leak = build(OWN, { "world-abc123.js": "export const w = 1;\n", "world-abc123.js.map": (d) => mapOf(d, ["src/admin/mock/world.ts"]) });
    expect(leak.code).toBe(1);
    expect(leak.out).toContain("world-abc123.js bundles src/admin/mock/world.ts");
    const blind = build(OWN, { "zones-abc123.js": "export const z = 1;\n" });
    expect(blind.code).toBe(1);
    expect(blind.out).toContain("zones-abc123.js has no source map");
    const tauri = build(OWN, { "x-1.js": "window.__TAURI_INTERNALS__;\n", "x-1.js.map": (d) => mapOf(d, ["src/api/adminWs.ts"]) });
    expect(tauri.code).toBe(1);
    expect(tauri.out).toContain("x-1.js mentions Tauri");
  });

  test("declarations that reach a launcher-only file fail", () => {
    const r = build(OWN, {});
    expect(r.code).toBe(0);
    const dist = mkdtempSync(join(tmpdir(), "kiln-admin-ui-dist-"));
    made.push(dist);
    mkdirSync(join(dist, "types", "admin"), { recursive: true });
    mkdirSync(join(dist, "types", "shell"), { recursive: true });
    writeFileSync(join(dist, "admin-ui.js"), BUNDLE);
    writeFileSync(join(dist, "admin-ui.js.map"), mapOf(dist, OWN));
    writeFileSync(join(dist, "admin-ui.css"), "");
    writeFileSync(join(dist, "types", "admin", "web.d.ts"), 'export type { Nav } from "../shell/nav";\n');
    writeFileSync(join(dist, "types", "shell", "nav.d.ts"), "export type Nav = string;\n");
    const p = Bun.spawnSync([process.execPath, SCRIPT, dist], { stdout: "pipe", stderr: "pipe" });
    expect(p.exitCode).toBe(1);
    expect(p.stdout.toString() + p.stderr.toString()).toContain("the declarations reach shell/nav.d.ts");
  });
});

// 32.17: tsc copied `/** where a step from "nothing set" lands; ... */` (StepRule.start, src/admin/pick/logic.ts) into
// the declarations, the old regex read it as an import of a package "nothing set" and build:admin-ui failed. Each
// comment and string below fails the old regexes (an undeclared "x", "y", "nothing set", "${string}", or "./nowhere"
// with no declaration); none of them is an import.
const COMMENTED_DTS = [
  '// re-exported for the pages, from "x" and nowhere else',
  '/* from "y" */',
  "/**",
  ' * where a step from "nothing set" lands; default the lower end, else 0',
  " */",
  '/* export * from "./nowhere" */',
  "export declare const note: \"import z from 'zz'\";",
  'export type Quoted = `from "${string}"`;',
  "export declare const x: unknown[];",
  "",
].join("\n");
const COMMENTED_JS = '// import x from "x"\n/* export * from "y" */\nexport const note = \'import z from "zz"\', rx = /from "rx"/g, t = `export * from "tt"`;\n';

describe("module-specifiers", () => {
  test("declarations: real import and export statements and import types count, comments and strings do not", () => {
    const dts = [
      '/// <reference types="vite/client" />',
      'import type { A } from "./a";',
      'import { B } from "./b";',
      'import * as React from "react";',
      'import "./side";',
      'export { C } from "./c";',
      'export type { D } from "./d";',
      'export * from "./e";',
      'export * as F from "./f";',
      COMMENTED_DTS,
      'export type T = `${typeof import("./g").K}-${string}`;',
      'export declare const v: A | B | import("./h").H;',
      'import I = require("./i");',
      'export declare const from: { from: "not-a-module"; "from": "neither" };',
      "export declare function f(from: string): typeof React;",
    ].join("\n");
    expect(declarationSpecifiers(dts)).toEqual(["./a", "./b", "react", "./side", "./c", "./d", "./e", "./f", "./g", "./h", "./i"]);
  });

  test("bundles: Bun's parser reads the imports, so comments, strings, templates and regular expressions name none", () => {
    const js = [
      COMMENTED_JS,
      'import { jsx } from "react/jsx-runtime";',
      'import "./side.js";',
      'export * from "zustand";',
      'export { a } from "./chunk-1.js";',
      'export const lazy = () => import("leaflet"), all = [jsx];',
    ].join("\n");
    expect(bundleSpecifiers(js).sort()).toEqual(["./chunk-1.js", "./side.js", "leaflet", "react/jsx-runtime", "zustand"]);
    expect(() => bundleSpecifiers('import { a } from "unterminated')).toThrow();
  });

  test("dropSideEffectImports drops the picked statements with their line breaks and leaves comments alone", () => {
    const text = 'import "./web.css";\n// import "./keep.css";\nimport "leaflet/dist/leaflet.css";\r\nimport "./other";\nexport declare const x: 1;\n';
    expect(dropSideEffectImports(text, (s) => s.endsWith(".css"))).toBe('// import "./keep.css";\nimport "./other";\nexport declare const x: 1;\n');
  });
});

describe("admin-ui-dist reads imports, not text", () => {
  test("comments and strings that say `from \"x\"` import nothing (red before: 32.17's StepRule.start comment)", () => {
    const r = build(OWN, { "admin-ui.js": BUNDLE + COMMENTED_JS, "types/admin/web.d.ts": COMMENTED_DTS });
    expect(r.out).toContain("@kiln/admin-ui: ok");
    expect(r.code).toBe(0);
  });

  test("real imports still count: an undeclared package fails, a relative one is followed, one in a comment is not", () => {
    const r = build(OWN, {
      "admin-ui.js": BUNDLE + 'import "marked";\n',
      "types/admin/web.d.ts": '// export * from "./commented"\nimport type { Pad } from "left-pad";\nexport type { Row } from "./row";\nexport declare const x: Pad | import("./gone").G;\n',
      "types/admin/row.d.ts": "export type Row = 1;\n",
      "types/admin/commented.d.ts": "export type Commented = 1;\n",
    });
    expect(r.code).toBe(1);
    expect(r.out).toContain("admin-ui.js imports marked, which packages/admin-ui/package.json does not declare");
    expect(r.out).toContain("admin/web.d.ts imports left-pad, which packages/admin-ui/package.json does not declare");
    expect(r.out).toContain("admin/web.d.ts: ./gone has no declaration");
    expect(r.out).not.toContain("commented");
    // reached declarations are kept, the rest dropped: the commented one was never reached
    expect(existsSync(join(r.dist, "types", "admin", "row.d.ts"))).toBe(true);
    expect(existsSync(join(r.dist, "types", "admin", "commented.d.ts"))).toBe(false);
  });

  test("a bundle that does not parse fails instead of passing unchecked", () => {
    const r = build(OWN, { "admin-ui.js": 'import { a } from "unterminated\n' });
    expect(r.code).toBe(1);
    expect(r.out).toContain("admin-ui.js does not parse, so its imports cannot be checked");
  });

  test("the stylesheet imports tsc copies into the declarations are dropped; one in a comment stays", () => {
    const r = build(OWN, { "types/admin/web.d.ts": 'import "./web.css";\nimport "leaflet/dist/leaflet.css";\n// import "./keep.css";\nexport declare const x: unknown[];\n' });
    expect(r.out).toContain("@kiln/admin-ui: ok");
    expect(r.code).toBe(0);
    expect(readFileSync(join(r.dist, "types", "admin", "web.d.ts"), "utf8")).toBe('// import "./keep.css";\nexport declare const x: unknown[];\n');
  });
});
