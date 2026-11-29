// Settings > Game & Kiln > SteamCMD (0.2.0-dev.31.31, Genshi on Nexus 301): the SteamCMD the launcher runs for its
// dedicated servers. The row is in the search under Game & Kiln, says what is in use now (the path, or steamcmd from
// PATH), sends null to clear it, and the browser mock checks a path the way the backend does (an absolute path to
// SteamCMD or its folder; anything else is refused).
import { expect, test } from "bun:test";
import type { AppInfo, LauncherSettings } from "../src/api/commands";
import { mockInvoke } from "../src/api/mock";
import { buildIndex } from "../src/pages/settings/searchIndex";
import { steamcmdNow, steamcmdValue } from "../src/pages/settings/steamcmd";
import type { SettingsCtx } from "../src/pages/settings/model";

const ctx = { info: { version: "0.2.0-dev" } as AppInfo, schema: null, values: {}, client: true, nexus: false, crucible: false, dist: "direct", tauri: false, festive: false } as unknown as SettingsCtx;

test("the SteamCMD row is in Game & Kiln's games group and found by its words", () => {
  const row = buildIndex(ctx).find((i) => i.id === "steamcmd");
  expect(row).toMatchObject({ section: "game", group: "games", label: "SteamCMD", hint: "Installs and updates your dedicated servers." });
  expect(row!.more).toContain("can't change it");
  expect(row!.words).toEqual(expect.arrayContaining(["SteamCMD", "dedicated server"]));
});

test("the row says which SteamCMD runs now, and an empty box clears the setting", () => {
  expect(steamcmdNow(null)).toBe("Installs and updates your dedicated servers. Now: steamcmd from PATH.");
  expect(steamcmdNow("  ")).toBe("Installs and updates your dedicated servers. Now: steamcmd from PATH.");
  expect(steamcmdNow("/opt/steamcmd/steamcmd.sh")).toBe("Installs and updates your dedicated servers. Now: /opt/steamcmd/steamcmd.sh");
  expect(steamcmdValue("  /opt/steamcmd/steamcmd.sh ")).toBe("/opt/steamcmd/steamcmd.sh");
  expect(steamcmdValue("   ")).toBeNull();
});

test("the mock checks a SteamCMD location like the backend", async () => {
  const cur = await mockInvoke<LauncherSettings>("app_settings_get", {});
  const set = (steamcmdPath: string | null) => mockInvoke<LauncherSettings>("app_settings_set", { settings: { ...cur, steamcmdPath } });
  expect((await set("/opt/steam")).steamcmdPath).toBe("/opt/steam/steamcmd.sh");
  expect((await set("/usr/games/steamcmd")).steamcmdPath).toBe("/usr/games/steamcmd");
  expect((await set("C:\\steamcmd\\steamcmd.exe")).steamcmdPath).toBe("C:\\steamcmd\\steamcmd.exe");
  await expect(set("steamcmd.sh")).rejects.toMatchObject({ code: "invalid_argument" });
  await expect(set("/usr/bin/bash.sh")).rejects.toMatchObject({ code: "invalid_argument" });
  expect((await set(null)).steamcmdPath).toBeUndefined();
});
