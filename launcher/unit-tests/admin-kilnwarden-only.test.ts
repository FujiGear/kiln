// Owner 2026-11-29 (spec section 7, answer 4): the admin deck-out is Kilnwarden only. The Kiln Launcher's host must not list
// or show any of it: not the pages, not the ops, not the topics, not the fields. catalog.ts is the gate; this test pins it
// and scans the sources so that a page cannot reach a Kilnwarden-only op past it.
import { afterEach, describe, expect, test } from "bun:test";
import { readdirSync, readFileSync, statSync } from "node:fs";
import { join, relative, resolve } from "node:path";
import { configureAdmin } from "../src/api/admin";
import {
  KILNWARDEN_ONLY_OPS, KILNWARDEN_ONLY_PAGES, KILNWARDEN_ONLY_TOPICS, hostAllowsOp, hostAllowsTopic, hostHasFeature, hostIsKilnwarden, pageListed,
} from "../src/admin/catalog";

const SRC = resolve(import.meta.dir, "..", "src");
afterEach(() => configureAdmin({ transport: null }));

describe("the host gate", () => {
  test("the Kiln Launcher (no host kind, or its own) has none of it", () => {
    for (const host of [undefined, {}, { kind: "launcher" as const }]) {
      configureAdmin({ transport: null, host });
      expect(hostIsKilnwarden()).toBe(false);
      for (const f of ["stats", "tally", "playerSessions"] as const) expect(hostHasFeature(f)).toBe(false);
      for (const op of Object.keys(KILNWARDEN_ONLY_OPS)) expect(hostAllowsOp(op)).toBe(false);
      for (const topic of Object.keys(KILNWARDEN_ONLY_TOPICS)) expect(hostAllowsTopic(topic)).toBe(false);
      for (const seg of KILNWARDEN_ONLY_PAGES) expect(pageListed(seg)).toBe(false);
    }
  });

  test("Kilnwarden has all of it", () => {
    configureAdmin({ transport: null, host: { kind: "kilnwarden" } });
    expect(hostIsKilnwarden()).toBe(true);
    for (const f of ["stats", "tally", "playerSessions"] as const) expect(hostHasFeature(f)).toBe(true);
    for (const op of Object.keys(KILNWARDEN_ONLY_OPS)) expect(hostAllowsOp(op)).toBe(true);
    for (const topic of Object.keys(KILNWARDEN_ONLY_TOPICS)) expect(hostAllowsTopic(topic)).toBe(true);
    for (const seg of KILNWARDEN_ONLY_PAGES) expect(pageListed(seg)).toBe(true);
  });

  test("the ops and pages that were always there stay in the launcher", () => {
    configureAdmin({ transport: null });
    for (const op of ["players", "teleport", "zones_add", "altars_list", "heal", "save_status"]) expect(hostAllowsOp(op)).toBe(true);
    for (const seg of ["players", "map", "zones", "combat", "items", "spawn", "world", "creatures", "gamedata", "permissions", "content", "saves", "crashes"]) expect(pageListed(seg)).toBe(true);
  });

  test("a Kilnwarden-only page is a page of the package, and the routes mount only the pages the host lists", () => {
    // (index.tsx pulls in the map's Leaflet, which needs a window: read its source)
    const index = readFileSync(join(SRC, "admin", "index.tsx"), "utf8");
    for (const seg of KILNWARDEN_ONLY_PAGES) expect(index).toContain(`["${seg}", `);
    expect(index).toContain("ADMIN_PAGES.filter(([seg]) => pageListed(seg))");
  });
});

/** Every .ts/.tsx under src/admin (the pages and what they use), as [path relative to src, text]. */
function sources(): [string, string][] {
  const out: [string, string][] = [];
  const walk = (dir: string) => {
    for (const name of readdirSync(dir)) {
      const p = join(dir, name);
      if (statSync(p).isDirectory()) {
        if (name === "mock" || name === "harness") continue;  // the browser mock and the web harness are test stand-ins
        walk(p);
      } else if (/\.tsx?$/.test(name)) out.push([relative(SRC, p), readFileSync(p, "utf8")]);
    }
  };
  walk(join(SRC, "admin"));
  return out;
}

/** The files that may name a Kilnwarden-only op (as a string; catalog.ts's own table has them as keys), and why each is behind the gate: the typed module and
 *  components that only a gated parent renders. A new file that names one fails the test until it is listed here. */
const MAY_NAME: Record<string, string[]> = {
  server_stats: ["admin/api/stats-admin.ts"],
  combat_tally: [
    "admin/api/stats-admin.ts",
    "admin/pages/AdminCombatPage.tsx",  // useHostOp("combat_tally") decides whether the Tally tab and its component exist
    "admin/pages/CombatTally.tsx",      // rendered only by that tab
  ],
};

describe("no page reaches a Kilnwarden-only op around the gate", () => {
  const files = sources();
  for (const op of Object.keys(KILNWARDEN_ONLY_OPS)) {
    test(op, () => {
      const named = files.filter(([, text]) => new RegExp(`["'\`]${op}["'\`]`).test(text)).map(([p]) => p).sort();
      expect(named).toEqual([...(MAY_NAME[op] ?? [])].sort());
    });
  }

  test("a page that shows the Tally tab asks the host first", () => {
    const page = files.find(([p]) => p === "admin/pages/AdminCombatPage.tsx")![1];
    expect(page).toContain('useHostOp("combat_tally")');
    const tally = files.find(([p]) => p === "admin/pages/CombatTally.tsx")![1];
    expect(tally).not.toContain("useHasOp");
  });

  test("the player session view and its columns are behind hostHasFeature", () => {
    const page = files.find(([p]) => p === "admin/pages/AdminPlayersPage.tsx")![1];
    expect(page).toContain('hostHasFeature("playerSessions")');
    // the new columns and the panel only come from that flag
    expect(page).toMatch(/sessions && /);
    expect(page).toMatch(/session=\{sessions \?/);
  });
});
