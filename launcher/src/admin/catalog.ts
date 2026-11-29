// Local game catalogs for the admin pages. Game-derived data is never in the repo or a build:
// it stays in launcher/assets-local/ (gitignored, dev) or <data>/admin-assets/ (release builds), and the pages read it
// through assetsRoot(). Without it the pages fall
// back to what the server reports (the `enemies` catalog, item_search).
import { useQuery } from "@tanstack/react-query";
import { adminHost, useHasOp } from "../api/admin";
import { t } from "../i18n";

/** The one base URL of the admin pages' local assets (layout: map/..., data/...), read when used (the host is set
 *  after the modules load):
 *  - VITE_KILN_ASSETS when set;
 *  - the host's (configureAdmin): a release build of the launcher uses the `kiln-asset` protocol, prefix admin/
 *    (src-tauri/src/assets.rs: $KILN_ADMIN_ASSETS, then <data>/admin-assets): kiln-asset://localhost/admin/, on Windows
 *    http://kiln-asset.localhost/admin/ (../api/adminTauri.ts); a web host serves its own;
 *  - else /assets-local/ (dev: vite, `tauri dev`, a plain browser; vite serves launcher/assets-local; under tauri dev
 *    WebKitGTK refuses custom-scheme images and CSS from the http://localhost:1420 page). */
export function assetsRoot(): string {
  const env = import.meta.env.VITE_KILN_ASSETS as string | undefined;
  if (env) return env.endsWith("/") ? env : `${env}/`;
  const host = adminHost().assetsRoot?.();
  if (host) return host.endsWith("/") ? host : `${host}/`;
  return "/assets-local/";
}

export interface CreatureTemplate {
  guid: string;
  template: string;
  name: string;
}

/** Creature template GUID -> name (the Enshrouded Interactive Map's data, MIT, Nicolas Ferreira), if fetched. */
export function useCreatureCatalog() {
  return useQuery({
    queryKey: ["assets-local", "creature-templates"],
    staleTime: Infinity,
    retry: false,
    queryFn: async (): Promise<CreatureTemplate[]> => {
      const r = await fetch(`${assetsRoot()}data/creature-templates.json`);
      if (!r.ok || !(r.headers.get("content-type") ?? "").includes("json")) return [];
      const d = (await r.json()) as Record<string, { template: string; name?: string }>;
      return Object.entries(d)
        .filter(([, c]) => c.name)
        .map(([guid, c]) => ({ guid, template: c.template, name: c.name! }))
        .sort((a, b) => a.name.localeCompare(b.name));
    },
  });
}

/** Turns Enemy_Wildlife_Wolf_T2 into "Wolf" */
export const prettyTemplate = (template?: string | null) =>
  template ? template.replace(/^(Base_)?(Enemy|Animal)_(Wildlife_|Wildbeast_)?/, "").replace(/_(T\d|AG2|Dungeon|Patrol)$/g, "").replace(/_/g, " ") : t("admin.catalog.creature");

// ---------------------------------------------------------------- what only Kilnwarden has (owner 2026-11-29)
//
// The deck-out of the admin pages (server stats, the combat tally, the players' session view, and lanes B3 to B5's
// spawners, raids, teams, bases, powers, item edits and progression rules) is for Kilnwarden's panel alone. The ops may
// live in Kiln.Admin and the pages in this package, but the Kiln Launcher's own host (its page list, its pages, its
// op checks) must not list or show any of them. Nothing else decides it: every page and panel of those features asks
// this module, and a host that does not say it is Kilnwarden (AdminHost.kind) is the launcher.
// The kw-altars work (the map's Flame Altars, zones placed by a click) is a separate request and stays in both.

/** Features only Kilnwarden has. `playerSessions` is no op of its own: it is what the players op's new fields and the
 *  host's activity log add to the Players page. */
export type KilnwardenFeature = "stats" | "tally" | "playerSessions";

/** Ops only Kilnwarden offers, with the feature each belongs to. A page asks `useHostOp(op)`, never `useHasOp(op)`. */
export const KILNWARDEN_ONLY_OPS: Readonly<Record<string, KilnwardenFeature>> = {
  server_stats: "stats",
  combat_tally: "tally",
};

/** Kiln.Admin's topics only Kilnwarden subscribes to. */
export const KILNWARDEN_ONLY_TOPICS: Readonly<Record<string, KilnwardenFeature>> = {
  tally: "tally",
};

/** Admin pages (route segments) only Kilnwarden lists and routes: the launcher's page list and routes leave them out. */
export const KILNWARDEN_ONLY_PAGES: readonly string[] = [];

/** True when the pages run in Kilnwarden's panel (the host said so); false in the Kiln Launcher and anywhere else. */
export const hostIsKilnwarden = (): boolean => adminHost().kind === "kilnwarden";

/** Whether this host has the feature. */
export const hostHasFeature = (_feature: KilnwardenFeature): boolean => hostIsKilnwarden();

/** Whether this host may use the op at all: any op that is not Kilnwarden-only, or any op in Kilnwarden. */
export const hostAllowsOp = (op: string): boolean => !(op in KILNWARDEN_ONLY_OPS) || hostIsKilnwarden();

/** Whether this host may subscribe to the topic. */
export const hostAllowsTopic = (topic: string): boolean => !(topic in KILNWARDEN_ONLY_TOPICS) || hostIsKilnwarden();

/** Whether the host lists and routes this admin page (route segment). */
export const pageListed = (segment: string): boolean => !KILNWARDEN_ONLY_PAGES.includes(segment) || hostIsKilnwarden();

/** `useHasOp` for an op the host may use: false in the launcher for a Kilnwarden-only op, whatever the server serves. */
export function useHostOp(op: string): boolean {
  const served = useHasOp(op);
  return served && hostAllowsOp(op);
}
