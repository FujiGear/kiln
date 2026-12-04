// Read-only view of a current boot and its capabilities (since 0.2.0-dev.32.15).
import type { BootJson, BuildCheck, CapabilitiesJson, CapabilityRow, ServerStatus } from "../api/commands";

export interface PartialMode {
  state: "verified" | "unverified" | "holds" | "unknown";
  /** null means unknown, not zero. Pending/session rows are counted separately. */
  off: CapabilityRow[] | null;
  pending: number;
  /** Expected on the opposite executable side, not gaps on this side. */
  otherSide: CapabilityRow[];
  side?: "client" | "server";
  safeIdle: string | null;
  /** A current Kiln boot was given: a missing count means this run did not report, not "start with Kiln". */
  live: boolean;
}

/** The core currently writes IDs, not display names. Human-readable segments keep the exact ID alongside them. */
export function featureDisplayName(name: string): string {
  return name.split(/[./]/).map((s) => {
    const words = s.replace(/[_-]/g, " ");
    return words.charAt(0).toUpperCase() + words.slice(1);
  }).join(" / ");
}

// Format 1 has no per-row side. These exact service IDs are client-only in ui_values_service.cpp
// (inventory_init), ui_snapshot_service.cpp, kiln-ui's init and kiln-vfx's side check. Deliberately NOT a
// kiln.ui.* prefix: kiln.ui.entitycheck serves the server's permission checks.
const clientServices = new Set([
  "kiln.ui", "kiln.ui.tick", "kiln.ui.input", "kiln.ui.widgets", "kiln.ui.theme", "kiln.ui.chrome", "kiln.ui.blocks",
  "kiln.ui.values", "kiln.ui.inventory", "kiln.ui.item_detail", "kiln.ui.slots", "kiln.ui.tints", "kiln.ui.chest",
  "kiln.ui.confirm", "kiln.ui.entityscreens", "kiln.ui.hudline", "kiln.ui.gamehud", "kiln.ui.screenrows", "kiln.ui.snapshot",
  "kiln.map", "kiln.render", "kiln.vfx",
]);

// Older managed wrappers use service-older for a missing client-only table. Exact emitted texts, not an
// English "client" substring: UiConfirm.NoService, UiEntityScreens.NoService, GameHudNative.NoService,
// GameScreenRowsNative.NoService, and UiCaps.Report (managed/services/Kiln.Ui).
const clientTableReasons = new Set([
  "kiln.ui.confirm is not here: a dedicated server, or a kiln-core older than 0.2.0-dev.32.2",
  "kiln.ui.entityscreens is not here: a dedicated server, or a kiln-core older than 0.2.0-dev.32.2",
  "kiln.ui.gamehud is not here (a dedicated server, or a kiln-core older than 0.2.0-dev.32.13)",
  "kiln.ui.screenrows is not here (a dedicated server, or a kiln-core older than 0.2.0-dev.32.15)",
  "kiln.ui.item_detail is not available", "kiln.ui.chest is not available", "kiln.ui.tints is not available",
]);

function expectedOnOtherSide(row: CapabilityRow, side: CapabilitiesJson["side"]): boolean {
  // Unknown states/reasons fail closed, even when the name looks like a client feature.
  if (row.state !== "unavailable") return false;
  if (row.reason === "wrong-side") return true;
  if (side !== "server") return false;
  if (row.reason === "service-older") return clientTableReasons.has(row.reasonText);
  if (row.reason !== "service-missing") return false;
  if (clientServices.has(row.name)) return true;
  // ServiceCaps.NeedsText: "needs <ID>" or "needs <ID>: <reasonText>". No prefix/name guesses.
  const needs = /^needs ([A-Za-z0-9._/-]+)(?:: .*|)$/.exec(row.reasonText);
  return !!needs && clientServices.has(needs[1]);
}

/** Callers discard stale boots. Play also supplies its current exe check: an update must not inherit the last
 * build's status. Never infer zero holds from a missing, unpaired or future-format capability report. */
export function partialMode(boot: BootJson | null | undefined, caps: CapabilitiesJson | null | undefined,
  current?: Pick<BuildCheck, "sha256" | "known"> | null): PartialMode {
  const sameBuild = !current || (!!boot?.exe?.sha256 && boot.exe.sha256.toLowerCase() === current.sha256.toLowerCase());
  const identified = boot?.format === 1 && /^[a-f0-9]{64}$/i.test(boot.exe?.sha256 ?? "");
  const verified = current?.known ?? (identified ? boot?.exe?.verified : undefined);
  const state = verified === true ? "verified" : verified === false ? "unverified" : "unknown";
  const empty: PartialMode = { state, off: null, pending: 0, otherSide: [], side: boot?.side,
    safeIdle: sameBuild ? boot?.safeIdle ?? null : null, live: !!boot };
  const bootTime = Date.parse(boot?.written ?? ""), capsTime = Date.parse(caps?.written ?? "");
  if (!sameBuild || !boot || boot.format !== 1 || !caps || caps.format !== 1 || caps.generation < 1 || caps.pid < 1
    || caps.pid !== boot.pid || caps.side !== boot.side || caps.kiln !== boot.kiln
    || !/^[a-f0-9]{64}$/i.test(boot.exe?.sha256 ?? "")
    || caps.exe.sha256?.toLowerCase() !== boot.exe?.sha256?.toLowerCase() || caps.exe.verified !== boot.exe?.verified
    || !Number.isFinite(bootTime) || !Number.isFinite(capsTime) || capsTime < bootTime) return empty;
  const otherSide = caps.capabilities.filter((r) => expectedOnOtherSide(r, caps.side));
  const off = caps.capabilities.filter((r) => r.state !== "available" && r.state !== "pending" && !expectedOnOtherSide(r, caps.side));
  return { state: state === "verified" && off.length ? "holds" : state,
    off, otherSide, side: caps.side, pending: caps.capabilities.filter((r) => r.state === "pending").length,
    safeIdle: caps.safeIdle ?? boot.safeIdle ?? null, live: true };
}

/** One selection for both starting and steady Overview. The backend rejects stale disk files using the
 * process start/mtime (including Wine PIDs); a new launcher flow also invalidates its cached old status.
 * Keep that flow's boundary after it completes, until the status query has caught up. */
export function serverPartialMode(status: Pick<ServerStatus, "state" | "pid" | "boot" | "capabilities"> &
  { build?: Pick<BuildCheck, "sha256" | "known"> | null },
  run: { startedAfter?: number; onWindows?: boolean; awaitingRun?: boolean } = {}): PartialMode {
  const live = status.state === "starting" || status.state === "running" || status.state === "stopping";
  let boot = live && status.boot?.side === "server" ? status.boot : null;
  if (boot && run.onWindows && boot.pid !== status.pid) boot = null;
  if (boot && run.startedAfter !== undefined) {
    // Boot.started is second-resolution. If that second overlaps the boundary, bootMs + written can
    // prove a later start. Ambiguous legacy reports stay unknown, never reuse the previous run.
    const started = Date.parse(boot.started ?? "");
    const written = Date.parse(boot.written);
    const measuredStart = boot.bootMs != null ? written - boot.bootMs : NaN;
    if (!(started >= run.startedAfter || (started + 1000 > run.startedAfter && measuredStart >= run.startedAfter))) boot = null;
  }
  return { ...partialMode(boot, boot ? status.capabilities : null, status.build), live: live || !!run.awaitingRun };
}
