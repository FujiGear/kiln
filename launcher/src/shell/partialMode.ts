// Read-only view of a current boot and its capabilities (since 0.2.0-dev.32.14).
import type { BootJson, BuildCheck, CapabilitiesJson, CapabilityRow } from "../api/commands";

export interface PartialMode {
  state: "verified" | "unverified" | "holds" | "unknown";
  /** null means unknown, not zero. Pending/session rows are counted separately. */
  off: CapabilityRow[] | null;
  pending: number;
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

/** Callers discard stale boots. Play also supplies its current exe check: an update must not inherit the last
 * build's status. Never infer zero holds from a missing, unpaired or future-format capability report. */
export function partialMode(boot: BootJson | null | undefined, caps: CapabilitiesJson | null | undefined,
  current?: Pick<BuildCheck, "sha256" | "known"> | null): PartialMode {
  const sameBuild = !current || (!!boot?.exe?.sha256 && boot.exe.sha256.toLowerCase() === current.sha256.toLowerCase());
  const identified = boot?.format === 1 && /^[a-f0-9]{64}$/i.test(boot.exe?.sha256 ?? "");
  const verified = current?.known ?? (identified ? boot?.exe?.verified : undefined);
  const state = verified === true ? "verified" : verified === false ? "unverified" : "unknown";
  const empty: PartialMode = { state, off: null, pending: 0, safeIdle: sameBuild ? boot?.safeIdle ?? null : null, live: !!boot };
  const bootTime = Date.parse(boot?.written ?? ""), capsTime = Date.parse(caps?.written ?? "");
  if (!sameBuild || !boot || boot.format !== 1 || !caps || caps.format !== 1 || caps.generation < 1 || caps.pid < 1
    || caps.pid !== boot.pid || caps.side !== boot.side || caps.kiln !== boot.kiln
    || !/^[a-f0-9]{64}$/i.test(boot.exe?.sha256 ?? "")
    || caps.exe.sha256?.toLowerCase() !== boot.exe?.sha256?.toLowerCase() || caps.exe.verified !== boot.exe?.verified
    || !Number.isFinite(bootTime) || !Number.isFinite(capsTime) || capsTime < bootTime) return empty;
  const off = caps.capabilities.filter((r) => r.state !== "available" && r.state !== "pending");
  return { state: state === "verified" && off.length ? "holds" : state,
    off, pending: caps.capabilities.filter((r) => r.state === "pending").length, safeIdle: caps.safeIdle ?? boot.safeIdle ?? null, live: true };
}
