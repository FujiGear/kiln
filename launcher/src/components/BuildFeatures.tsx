// Current build + runtime availability, shared by Play and the dedicated server overview. Read-only.
import { useT } from "../i18n";
import type { CapabilityRow } from "../api/commands";
import { StatusPill } from "../ui";
import { featureDisplayName, type PartialMode } from "../shell/partialMode";
import "./build-features.css";

export function BuildFeatures({ view }: { view: PartialMode }) {
  const t = useT();
  const label = view.state === "verified" ? t("buildFeatures.verified") : view.state === "unverified" ? t("buildFeatures.unverified")
    : view.state === "holds" ? t("buildFeatures.holds") : t("buildFeatures.unknown");
  const count = view.off?.length;
  return <section className="k-build-features" aria-label={t("buildFeatures.title")}>
    <div className="k-build-features-head">
      <span>{t("buildFeatures.title")}</span>
      <StatusPill tone={view.state === "verified" ? "ok" : view.state === "unknown" ? "idle" : "warn"}>{label}</StatusPill>
      {count === 0 && <span>{t("buildFeatures.off", { count })}</span>}
      {view.side !== "server" && view.pending > 0 && <small>{t("buildFeatures.pending", { count: view.pending })}</small>}
    </div>
    {view.safeIdle && <p>{t("buildFeatures.safeIdle", { reason: view.safeIdle })}</p>}
    {view.off === null ? <p>{view.live ? t("buildFeatures.missingRun") : t("buildFeatures.missing")}</p> : !!count && <details>
      <summary>{t("buildFeatures.off", { count })} <span>{t("buildFeatures.details")}</span></summary>
      <p>{t("buildFeatures.scope")}</p>
      <FeatureRows rows={view.off} />
    </details>}
    {view.side === "server" && view.pending > 0 && <p>{t("buildFeatures.pending", { count: view.pending })}</p>}
    {view.otherSide.length > 0 && <details>
      <summary>{t(view.side === "server" ? "buildFeatures.clientFeatures" : "buildFeatures.serverFeatures")}
        <span>{t("buildFeatures.otherSideCount", { count: view.otherSide.length })}</span></summary>
      <FeatureRows rows={view.otherSide} />
    </details>}
  </section>;
}

function FeatureRows({ rows }: { rows: CapabilityRow[] }) {
  const t = useT();
  return <ul className="k-build-features-list">
    {rows.map((row) => <li key={row.name}>
      <div><b>{featureDisplayName(row.name)}</b><code>{row.name}</code></div>
      <p>{row.reasonText || t("buildFeatures.noReason", { reason: row.reason })}</p>
    </li>)}
  </ul>;
}
