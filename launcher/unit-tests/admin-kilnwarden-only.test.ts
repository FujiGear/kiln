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

/** The files that may name a Kilnwarden-only op (as a string), and why each is behind the gate. A new file that names one
 *  fails the test until it is listed here with its reason. (catalog.ts's table of the first lane's ops has them as keys.) */
const MAY_NAME: Record<string, string> = {
  "admin/catalog.ts": "the gate's own lists (lane B5's op names)",
  "admin/api/stats-admin.ts": "typed calls; pages ask useHostOp first",
  "admin/api/creatures-admin.ts": "typed calls and the lists the gate is built from (lane B3)",
  "admin/api/protect-admin.ts": "typed calls and the lists the gate is built from (lane B4)",
  "admin/pages/AdminCombatPage.tsx": "useHostOp(\"combat_tally\") decides whether the Tally tab and its component exist",
  "admin/pages/CombatTally.tsx": "rendered only by that tab",
  "admin/pages/AdminSpawnersPage.tsx": "a Kilnwarden-only page: routed only where pageListed(\"spawners\")",
  "admin/pages/AdminRaidsPage.tsx": "a Kilnwarden-only page: routed only where pageListed(\"raids\")",
  "admin/pages/AdminTeamsPage.tsx": "a Kilnwarden-only page: routed only where pageListed(\"teams\")",
  "admin/pages/AdminBasesPage.tsx": "a Kilnwarden-only page: routed only where pageListed(\"bases\")",
  "admin/map/MapView.tsx": "the map's places, base overlay and team dots: each asks useHostOp / hostHasFeature first",
  "admin/pages/AdminZonesPage.tsx": "its new fields come only from useProtectFeatures (the host's setProtectFeaturesShown)",
  "admin/pages/players/PowersPanel.tsx": "mounted by the Players page only for hostHasFeature(\"powers\")",
  "admin/pages/items/ItemEditsPanel.tsx": "mounted by the Items page only for hostHasFeature(\"itemEdits\")",
  "admin/pages/items/ProgressionRulesPanel.tsx": "mounted by the Items page only for hostHasFeature(\"progression\")",
};

describe("no page reaches a Kilnwarden-only op around the gate", () => {
  const files = sources();
  const OPS = Object.keys(KILNWARDEN_ONLY_OPS);
  const source = (path: string) => files.find(([p]) => p === path)![1];

  test("only the listed files name one", () => {
    const named = files.filter(([, text]) => OPS.some((op) => new RegExp(`["'\`]${op}["'\`]`).test(text))).map(([p]) => p).sort();
    expect(named).toEqual(Object.keys(MAY_NAME).sort());
  });

  test("the gate has every op of the lanes (the deck-out's whole op list)", () => {
    expect(OPS.length).toBe(2 + 15 + 12 + 2 + 4 + 2);
    for (const op of ["server_stats", "combat_tally", "places_set", "raid_launch", "teams_member", "pvp_set", "objects_remove", "chest_label", "powers_set", "item_edits_set", "progression_rules_set"])
      expect(KILNWARDEN_ONLY_OPS).toHaveProperty(op);
    // creature_spawn is an older op that gained fields: it stays for both hosts
    expect(KILNWARDEN_ONLY_OPS).not.toHaveProperty("creature_spawn");
    expect(Object.keys(KILNWARDEN_ONLY_TOPICS).sort()).toEqual(["raids", "spawners", "tally"]);
    expect([...KILNWARDEN_ONLY_PAGES].sort()).toEqual(["bases", "raids", "spawners", "teams"]);
  });

  test("a page that shows the Tally tab asks the host first", () => {
    expect(source("admin/pages/AdminCombatPage.tsx")).toContain('useHostOp("combat_tally")');
    expect(source("admin/pages/CombatTally.tsx")).not.toContain("useHasOp");
  });

  test("the player session view and its columns are behind hostHasFeature", () => {
    const page = source("admin/pages/AdminPlayersPage.tsx");
    expect(page).toContain('hostHasFeature("playerSessions")');
    expect(page).toMatch(/sessions && /);
    expect(page).toMatch(/session=\{sessions \?/);
  });

  test("lane B5's panels are mounted only for a host that has their feature", () => {
    expect(source("admin/pages/AdminPlayersPage.tsx")).toContain('hostHasFeature("powers")');
    const items = source("admin/pages/AdminItemsPage.tsx");
    expect(items).toContain('hostHasFeature("itemEdits")');
    expect(items).toContain('hostHasFeature("progression")');
    // and the pages that name no op themselves call no panel of the lane without it
    expect(items).toMatch(/view === "edits" && edits/);
    expect(items).toMatch(/view === "progression" && progression/);
  });

  test("the Zones page's new fields wait for the host (setProtectFeaturesShown, off by default)", () => {
    expect(source("admin/pages/AdminZonesPage.tsx")).toContain("useProtectFeatures()");
    expect(source("admin/api/protect-admin.ts")).toContain("let featuresShown = false;");
    expect(source("admin/api/protect-admin.ts")).toMatch(/return featuresShown && has;/);
  });

  test("a Kilnwarden-only page is a page of the package, and the routes mount only the pages the host lists", () => {
    // (index.tsx pulls in the map's Leaflet, which needs a window: read its source)
    const index = source("admin/index.tsx");
    for (const seg of KILNWARDEN_ONLY_PAGES) expect(index).toContain(`["${seg}", `);
    expect(index).toContain("ADMIN_PAGES.filter(([seg]) => pageListed(seg))");
  });
});
