import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import verified from "./fixtures/partial-mode/verified.json";
import builds from "./fixtures/partial-mode/builds.json";
import unverified from "./fixtures/partial-mode/unverified.json";
import holds from "./fixtures/partial-mode/holds.json";
import missing from "./fixtures/partial-mode/missing.json";
import dedicated from "./fixtures/partial-mode/dedicated.json";
import * as partialModes from "../src/shell/partialMode";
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

const serverBoot = dedicated.boot as BootJson;
const serverCaps = dedicated.capabilities as CapabilitiesJson;
const serverView = (rows: CapabilitiesJson["capabilities"]) => partialMode(serverBoot, { ...serverCaps, capabilities: rows });

test("a dedicated server leads with real gaps, not client-only rows", () => {
  const v = partialMode(serverBoot, serverCaps);
  expect(v.off?.map((r) => r.name)).toEqual(["terrain.carve", "kiln.ui.entitycheck", "ui.real_gap"]);
  expect(v.pending).toBe(1);
  expect(v.otherSide.map((r) => r.name)).toEqual(["client.crosshair", "assets.textures", "kiln.ui", "kiln.ui.values", "ui.values.detail", "ui.confirm"]);
  const html = renderToStaticMarkup(<BuildFeatures view={v} />);
  expect(html).toContain("3 features off");
  expect(html).toContain("Client features (normal on a dedicated server)");
  expect(html.indexOf("3 features off")).toBeLessThan(html.indexOf("1 waiting for the session"));
  expect(html.indexOf("1 waiting for the session")).toBeLessThan(html.indexOf("Client features"));
});

test("normal other-side rows do not change a verified headline to holds", () => {
  const rows = serverCaps.capabilities.filter((r) => ["client.crosshair", "kiln.ui", "ui.confirm"].includes(r.name));
  expect(serverView(rows)).toMatchObject({ state: "verified", off: [], pending: 0, otherSide: rows });
});

test("the client's missing UI services and symbols remain real gaps; wrong-side reverses", () => {
  const caps = { ...serverCaps, side: "client" as const };
  const boot = { ...serverBoot, side: "client" as const };
  expect(partialMode(boot, caps).off?.map((r) => r.name)).toEqual([
    "terrain.carve", "kiln.ui", "kiln.ui.values", "ui.values.detail", "ui.confirm", "kiln.ui.entitycheck", "ui.real_gap",
  ]);
  const row = { name: "replication.loopback", state: "unavailable", reason: "wrong-side", reasonText: "the loopback harness runs on lab servers", source: "host" };
  const v = partialMode(boot, { ...caps, capabilities: [row] });
  expect(v).toMatchObject({ state: "verified", off: [], otherSide: [row] });
  expect(renderToStaticMarkup(<BuildFeatures view={v} />)).toContain("Server features (normal on a game client)");
});

test("no prefix or English substring guessing, and unknown states/reasons remain off", () => {
  for (const change of [
    { name: "kiln.ui.future" }, { name: "kiln.ui.entitycheck" }, { name: "kiln.ui.ammo" },
    { reason: "faulted" }, { reason: "policy" }, { reason: "other-42" }, { state: "future" },
  ]) {
    const row = { name: "kiln.ui", state: "unavailable", reason: "service-missing", reasonText: "client only", source: "core", ...change };
    expect(serverView([row]).off).toEqual([row]);
  }
  for (const reasonText of ["client only", "client-only", "needs kiln.ui.future", "needs kiln.ui: failed (client only?)", "a client only feature failed"]) {
    const row = { name: "ui.real_gap", state: "unavailable", reason: "symbol-missing", reasonText, source: "sigdb" };
    expect(serverView([row]).off).toEqual([row]);
  }
});

test("format-1 service-missing dependency text uses the exact ServiceCaps grammar", () => {
  for (const reasonText of ["needs kiln.ui", "needs kiln.ui: kiln-ui.dll skipped: kiln_plugin_main returned 3 (unavailable); kiln.log says why",
    "needs kiln.ui.values: service kiln.ui.values v1 did not start (its init said no); kiln.log says why"]) {
    const row = { name: "ui.values.detail", state: "unavailable", reason: "service-missing", reasonText, source: "host" };
    expect(serverView([row]).otherSide).toEqual([row]);
  }
  for (const reasonText of ["needs kiln.ui.future", "needs kiln.ui.entitycheck", "maybe needs kiln.ui", "needs kiln.ui.widgetsBroken"]) {
    const row = { name: "ui.real_gap", state: "unavailable", reason: "service-missing", reasonText, source: "host" };
    expect(serverView([row]).off).toEqual([row]);
  }
});

test("pending and available rows never enter the other-side bucket", () => {
  const rows = ["available", "pending"].map((state) => ({ name: `test.${state}`, state, reason: "wrong-side", reasonText: "", source: "host" }));
  expect(serverView(rows)).toMatchObject({ state: "verified", off: [], pending: 1, otherSide: [] });
});

test("server run selection rejects cached boots during a restart, including a reused Wine PID", () => {
  const status = { state: "running" as const, pid: serverBoot.pid, boot: serverBoot, capabilities: serverCaps,
    build: { sha256: serverBoot.exe!.sha256!, known: true } };
  const restart = Date.parse("2026-12-03T17:00:00Z");
  expect(partialModes.serverPartialMode(status, { startedAfter: restart })).toMatchObject({ off: null, live: true, state: "verified" });
  // The old process can rewrite boot.json while shutting down; its start is still the previous run.
  expect(partialModes.serverPartialMode({ ...status, boot: { ...serverBoot, written: "2026-12-03T17:00:03Z" } },
    { startedAfter: restart }).off).toBeNull();
  const boot = { ...serverBoot, started: "2026-12-03T17:00:02Z", written: "2026-12-03T17:00:04Z" };
  const caps = { ...serverCaps, written: "2026-12-03T17:00:05Z" };
  expect(partialModes.serverPartialMode({ ...status, boot, capabilities: caps }, { startedAfter: restart }).off?.length).toBe(3);
  expect(partialModes.serverPartialMode({ ...status, boot, capabilities: serverCaps }, { startedAfter: restart }).off).toBeNull();
});

test("one server panel selection for missing, stopped, wrong-side and platform PID cases", () => {
  const status = { state: "running" as const, pid: 7000, boot: serverBoot, capabilities: serverCaps };
  expect(partialModes.serverPartialMode(status).off?.length).toBe(3); // Linux PID differs from Wine PID
  expect(partialModes.serverPartialMode(status, { onWindows: true }).off).toBeNull();
  expect(partialModes.serverPartialMode({ ...status, pid: serverBoot.pid }, { onWindows: true }).off?.length).toBe(3);
  expect(partialModes.serverPartialMode({ ...status, boot: null })).toMatchObject({ off: null, live: true });
  expect(partialModes.serverPartialMode({ ...status, state: "starting", boot: null })).toMatchObject({ off: null, live: true });
  expect(partialModes.serverPartialMode({ ...status, state: "stopped" })).toMatchObject({ off: null, live: false });
  expect(partialModes.serverPartialMode({ ...status, boot: verified.boot as BootJson })).toMatchObject({ off: null, state: "unknown" });
});

test("Overview owns one panel render site shared by starting and steady states", () => {
  const page = readFileSync(new URL("../src/pages/servers/ServerOverviewPage.tsx", import.meta.url), "utf8");
  expect(page.match(/<BuildFeatures\b/g)?.length).toBe(1);
});

test("second-resolution boot times are conservative at a subsecond restart boundary", () => {
  const startedAfter = Date.parse("2026-12-03T16:00:00.250Z");
  const status = { state: "running" as const, pid: serverBoot.pid, capabilities: { ...serverCaps, written: "2026-12-03T16:00:03Z" },
    boot: { ...serverBoot, started: "2026-12-03T16:00:00Z", written: "2026-12-03T16:00:02Z", bootMs: 1000 } };
  expect(partialModes.serverPartialMode(status, { startedAfter }).off?.length).toBe(3);
  expect(partialModes.serverPartialMode({ ...status, boot: { ...status.boot, bootMs: undefined } }, { startedAfter }).off).toBeNull();
  expect(partialModes.serverPartialMode({ ...status, boot: { ...status.boot, started: "invalid" } }, { startedAfter }).off).toBeNull();
  expect(partialModes.serverPartialMode({ ...status, state: "stopped", boot: null }, { startedAfter, awaitingRun: true }))
    .toMatchObject({ off: null, live: true });
});

test("legacy service-older fallbacks are exact strings still emitted by Kiln", () => {
  const cases = [
    ["UiConfirm.cs", "kiln.ui.confirm is not here: a dedicated server, or a kiln-core older than 0.2.0-dev.32.2"],
    ["UiEntityScreens.cs", "kiln.ui.entityscreens is not here: a dedicated server, or a kiln-core older than 0.2.0-dev.32.2"],
    ["GameHud.cs", "kiln.ui.gamehud is not here (a dedicated server, or a kiln-core older than 0.2.0-dev.32.13)"],
    ["GameScreenRows.cs", "kiln.ui.screenrows is not here (a dedicated server, or a kiln-core older than 0.2.0-dev.32.15)"],
    ...["item_detail", "chest", "tints"].map((name) => ["UiCapabilities.cs", `kiln.ui.${name} is not available`]),
  ];
  for (const [file, reasonText] of cases) {
    const source = readFileSync(new URL(`../../managed/services/Kiln.Ui/${file}`, import.meta.url), "utf8");
    expect(source).toContain(`"${reasonText}"`);
    const row = { name: "ui.test", state: "unavailable", reason: "service-older", reasonText, source: "host" };
    expect(serverView([row]).otherSide).toEqual([row]);
    expect(serverView([{ ...row, reasonText: reasonText + " changed" }]).off).toHaveLength(1);
  }
});

test("unavailable session rows and missing reports are not silently treated as normal", () => {
  const row = { name: "session.test", state: "unavailable", reason: "session", reasonText: "no world is loaded yet", source: "host", session: true };
  expect(serverView([row])).toMatchObject({ off: [row], pending: 0, otherSide: [] });
  expect(partialMode(serverBoot, { ...serverCaps, format: 2 })).toMatchObject({ off: null, otherSide: [] });
});

test("Play keeps its existing pending headline and off list when no row is wrong-side", () => {
  const html = renderToStaticMarkup(<BuildFeatures view={view(holds)} />);
  expect(html).toContain('<small>1 waiting for the session</small>');
  expect(html).not.toContain("normal on a game client");
  expect(html.match(/<details/g)).toHaveLength(1);
});
