import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import verified from "./fixtures/partial-mode/verified.json";
import builds from "./fixtures/partial-mode/builds.json";
import unverified from "./fixtures/partial-mode/unverified.json";
import holds from "./fixtures/partial-mode/holds.json";
import missing from "./fixtures/partial-mode/missing.json";
import { featureDisplayName, partialMode } from "../src/shell/partialMode";
import { BuildFeatures } from "../src/components/BuildFeatures";
import type { BootJson, CapabilitiesJson } from "../src/api/commands";
import { flatten, placeholders } from "../src/i18n/format";
import en from "../src/i18n/en.json";
import { readdirSync, readFileSync } from "node:fs";

const view = (f: typeof verified | typeof missing) => partialMode(f.boot as BootJson, f.capabilities as CapabilitiesJson | null);

test("verified, unverified, verified with holds, and missing snapshots", () => {
  expect(view(verified)).toMatchObject({ state: "verified", off: [], pending: 0 });
  expect(view(unverified)).toMatchObject({ state: "unverified", pending: 1 });
  expect(view(holds)).toMatchObject({ state: "holds", pending: 1 });
  expect(view(holds).off.map((r) => r.name)).toEqual(["terrain.carve"]);
  expect(view(missing)).toMatchObject({ state: "verified", off: null });
  expect(partialMode(null, null)).toMatchObject({ state: "unknown", off: null });
});

test("mismatched run, side, executable, or older capabilities never say zero off", () => {
  for (const change of [{ pid: 1 }, { side: "server" }, { exe: { sha256: "b".repeat(64), verified: true } },
    { written: "2026-12-03T15:00:00Z" }, { format: 2 }, { kiln: "old" }]) {
    expect(partialMode(verified.boot as BootJson, { ...verified.capabilities, ...change } as CapabilitiesJson).off).toBeNull();
  }
});

test("a future-format or unidentified boot cannot certify a build", () => {
  expect(partialMode({ ...verified.boot, format: 2 } as BootJson, null).state).toBe("unknown");
  expect(partialMode({ ...verified.boot, exe: { verified: true } } as BootJson, null).state).toBe("unknown");
});

test("safe idle and an empty runtime reason remain readable", () => {
  const boot = { ...holds.boot, hooks: false, safeIdle: "Unverified build policy" };
  const caps = { ...holds.capabilities, hooks: false, safeIdle: "Unverified build policy",
    capabilities: [{ name: "terrain.carve", state: "unavailable", reason: "policy", reasonText: "", source: "core" }] };
  const html = renderToStaticMarkup(<BuildFeatures view={partialMode(boot as BootJson, caps as CapabilitiesJson)} />);
  expect(html).toContain("Hooks are off: Unverified build policy");
  expect(html).toContain("Kiln gave no explanation (reason: policy).");
});

test("current install identity wins over a stale boot after an update", () => {
  expect(partialMode(verified.boot as BootJson, verified.capabilities as CapabilitiesJson,
    { sha256: "b".repeat(64), known: false })).toMatchObject({ state: "unverified", off: null });
  expect(partialMode(null, null, { sha256: "a".repeat(64), known: true })).toMatchObject({ state: "verified", off: null });
});

test("unknown row states fail closed; pending is not counted as off", () => {
  const caps = { ...holds.capabilities, capabilities: [...holds.capabilities.capabilities,
    { name: "future.row", state: "future", reason: "other-42", reasonText: "A future reason", source: "core" }] };
  expect(partialMode(holds.boot as BootJson, caps as CapabilitiesJson).off?.length).toBe(2);
});

test("compact accessible disclosure names features and preserves the runtime reason", () => {
  const html = renderToStaticMarkup(<BuildFeatures view={view(holds)} />);
  expect(html).toContain("Verified with holds");
  expect(html).toContain("1 feature off");
  expect(html).toContain("<details");
  expect(html).toContain("<summary");
  expect(html).toContain("Terrain / Carve");
  expect(html).toContain("This build has no terrain qualification.");
  expect(html).toContain("1 waiting for the session");
  // a running Kiln boot without its report is not told to "start with Kiln"; no current boot is
  const running = renderToStaticMarkup(<BuildFeatures view={view(missing)} />);
  expect(running).toContain("Kiln has not reported this run’s features.");
  expect(running).not.toContain("Start with Kiln");
  expect(renderToStaticMarkup(<BuildFeatures view={partialMode(null, null, { sha256: "a".repeat(64), known: true })} />))
    .toContain("Start with Kiln to see this run’s features.");
  expect(featureDisplayName("ui.entity_screens.chest")).toBe("Ui / Entity screens / Chest");
});

// The shipped sigdb records, read the way kiln_manage::direct::known_in_game reads them: a supported build that lost its
// record (or its verified flag) would show "Unverified" to every player on it.
test.each(builds)("static identity replay: $side $build keeps its record verdict", (build) => {
  const rec = JSON.parse(readFileSync(new URL(`../../sigdb/builds/${build.side}/${build.sha256}.json`, import.meta.url), "utf8"));
  const known = rec.sha256 === build.sha256 && (rec.side === undefined || rec.side === build.side) && rec.verified === true;
  expect(known).toBe(build.verified);
  const boot = { ...verified.boot, side: build.side, exe: { sha256: build.sha256, verified: known } } as BootJson;
  const caps = { ...verified.capabilities, side: build.side, exe: boot.exe } as CapabilitiesJson;
  expect(partialMode(boot, caps, { sha256: build.sha256, known })).toMatchObject({ state: "verified", off: [] });
  expect(partialMode(boot, { ...caps, capabilities: holds.capabilities.capabilities })).toMatchObject({ state: "holds" });
});

test("all 11 languages have the status labels and matching placeholders", () => {
  const base = flatten(en);
  const keys = Object.keys(base).filter((k) => k.startsWith("buildFeatures."));
  expect(keys.length).toBeGreaterThanOrEqual(10);
  const files = readdirSync(new URL("../src/i18n/", import.meta.url)).filter((f) => f.endsWith(".json"));
  expect(files.length).toBe(11);
  for (const file of files) {
    const table = flatten(JSON.parse(readFileSync(new URL(`../src/i18n/${file}`, import.meta.url), "utf8")));
    for (const key of keys) {
      expect(table[key], `${file}: ${key}`).toBeTruthy();
      expect(placeholders(table[key]).sort()).toEqual(placeholders(base[key]).sort());
    }
  }
});
