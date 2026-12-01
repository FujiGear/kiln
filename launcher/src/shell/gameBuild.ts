// (0.2.0-dev.32.7) The game build the Play page's header and the Runtime page's chain say. Before, both read the
// install record's `buildId` (the one Steam had when the folder was added) and the last boot's `exe.verified` (the run
// before a game update), so after an update the header said the old build "verified" while the banner under it said
// Kiln does not know this build. Now: Steam's build id as the app manifest says it now (`GameStatus.steamBuild`), and
// "verified" only from the check of the exe as it is now (`GameStatus.build`, the same the unknown-build banner reads).
import type { GameInstall, GameStatus } from "../api/commands";
import { t } from "../i18n";

export interface CurrentBuild {
  /** Steam's build id: the app manifest's now, else the install record's. Null when neither says. */
  build: string | null;
  /** Kiln has a verified record of the exe as it is now; null when that cannot be told (no status yet, exe unreadable). */
  verified: boolean | null;
  /** The exe's sha256 as it is now: for a hover only, never in the line itself. */
  sha256: string | null;
}

export function currentBuild(game: Pick<GameInstall, "buildId">, status: Pick<GameStatus, "steamBuild" | "build"> | null | undefined): CurrentBuild {
  return {
    build: status?.steamBuild ?? game.buildId ?? null,
    verified: status?.build ? status.build.known : null,
    sha256: status?.build?.sha256 ?? null,
  };
}

/** "build 27063612, verified" / "build 27063612, not verified yet" / "build 27063612"; null without a build id (the
 *  caller says its own words then). `at` picks the page's keys (`play.*` or `runtime.chain.*`). */
export function buildLine(b: CurrentBuild, at: "play" | "runtime.chain"): string | null {
  if (!b.build) return null;
  const build = b.build;
  // the keys written out, so the i18n check (scripts/i18n-check.ts --source) finds each one
  if (at === "play") {
    return b.verified === true ? t("play.buildVerified", { build }) : b.verified === false ? t("play.buildNotVerified", { build }) : t("play.build", { build });
  }
  return b.verified === true ? t("runtime.chain.buildVerified", { build }) : b.verified === false ? t("runtime.chain.buildNotVerified", { build }) : t("runtime.chain.build", { build });
}

/** The hover of the line: the exe's sha256 (the raw identity stays out of the line). */
export function buildTip(b: CurrentBuild): string | undefined {
  return b.sha256 ? t("play.buildTip", { sha: b.sha256 }) : undefined;
}
