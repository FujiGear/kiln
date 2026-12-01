// shell/gameBuild.ts (0.2.0-dev.32.7): the Play header's and the Runtime chain's game build. After two game updates the
// header said "build 26430625, verified" (the install record's build id and the last boot's word) while the banner
// under it said Kiln does not know the build: now Steam's build id as the app manifest says it now, and "verified" only
// from the check of the exe as it is now (the banner's own source), never a raw hash in the line.
import { describe, expect, test } from "bun:test";
import { buildLine, buildTip, currentBuild } from "../src/shell/gameBuild";
import type { BuildCheck } from "../src/api/commands";

const UPDATED_SHA = "20f1d447dffb" + "7".repeat(52);
const unknown: BuildCheck = { sha256: UPDATED_SHA, short: UPDATED_SHA.slice(0, 12), known: false, from: "game" };
const known: BuildCheck = { ...unknown, known: true };

describe("the game build the header says", () => {
  test("a game updated since the folder was added: the manifest's build, not verified yet, no hash in the line", () => {
    const b = currentBuild({ buildId: "26430625" }, { steamBuild: "27063612", build: unknown });
    expect(b).toEqual({ build: "27063612", verified: false, sha256: UPDATED_SHA });
    const line = buildLine(b, "play");
    expect(line).toBe("build 27063612, not verified yet");
    expect(line).not.toContain("26430625");
    expect(line).not.toMatch(/verified$/);
    expect(line).not.toMatch(/[0-9a-f]{12}/);
    // the hash only in the hover
    expect(buildTip(b)).toContain(UPDATED_SHA);
  });

  test("a build Kiln has a verified record of says verified", () => {
    expect(buildLine(currentBuild({ buildId: "27063612" }, { steamBuild: "27063612", build: known }), "play")).toBe("build 27063612, verified");
  });

  test("no check of the exe (no status yet, exe unreadable): the build without a verdict", () => {
    expect(buildLine(currentBuild({ buildId: "26430625" }, undefined), "play")).toBe("build 26430625");
    expect(buildLine(currentBuild({ buildId: "26430625" }, { build: undefined }), "play")).toBe("build 26430625");
    expect(buildTip(currentBuild({ buildId: "26430625" }, undefined))).toBeUndefined();
  });

  test("no manifest (a folder added by hand): the record's build id with the current check", () => {
    expect(buildLine(currentBuild({ buildId: "26430625" }, { build: unknown }), "play")).toBe("build 26430625, not verified yet");
  });

  test("no build id anywhere: the caller's own words", () => {
    expect(buildLine(currentBuild({ buildId: null }, { build: known }), "play")).toBeNull();
  });

  test("the Runtime page's chain says the same with its own words", () => {
    const b = currentBuild({ buildId: "26430625" }, { steamBuild: "27063612", build: unknown });
    expect(buildLine(b, "runtime.chain")).toBe("Build 27063612, not verified yet");
    expect(buildLine({ ...b, verified: true }, "runtime.chain")).toBe("Build 27063612, verified");
    expect(buildLine({ ...b, verified: null }, "runtime.chain")).toBe("Build 27063612");
  });
});
