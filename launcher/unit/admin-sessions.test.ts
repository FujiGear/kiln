// The Players page's session view (src/admin/sessions.ts; Kilnwarden only): the live list joined to the host's own log, the
// players seen but not on, and the name of a player's server user group.
import { expect, test } from "bun:test";
import type { AdminPlayerActivity } from "../src/api/admin";
import type { SeenPlayer } from "../src/admin/history";
import { activityOf, seenRows, userGroupName } from "../src/admin/sessions";

const act = (o: Partial<AdminPlayerActivity> & { name: string }): AdminPlayerActivity => ({
  steamId: null, online: false, joins: 1, playedSeconds: 0, playedDays: 30, sessionSeconds: null, firstSeen: null, lastSeen: null, ...o,
});
const seen = (steamId: string, name: string, firstSeen: number, lastSeen: number): SeenPlayer => ({ steamId, name, firstSeen, lastSeen });

test("a live player's log record is found by SteamID64, else by name when the log has no id", () => {
  const log = [act({ name: "Wren", steamId: "76561198000000002", joins: 7 }), act({ name: "Ash", joins: 3 })];
  expect(activityOf({ steamId: "76561198000000002", name: "Someone else" }, log)?.joins).toBe(7);
  expect(activityOf({ steamId: "76561198000000009", name: "Ash" }, log)?.joins).toBe(3);
  expect(activityOf({ steamId: "76561198000000009", name: "Wren" }, log)).toBeUndefined();  // Wren's record has an id: not this one
  expect(activityOf({ steamId: undefined, name: "Ash" }, undefined)).toBeUndefined();
});

test("the seen list joins history and log by SteamID64 and adds the log's own players", () => {
  const known = [seen("76561198000000001", "Ash", 1000, 5000), seen("76561198000000002", "Wren", 0, 0)];
  const log = [
    act({ name: "Ash", steamId: "76561198000000001", joins: 4, playedSeconds: 7200, firstSeen: "2026-11-01T00:00:00Z", lastSeen: "2026-11-20T00:00:00Z" }),
    act({ name: "Brin", steamId: "76561198000000003", joins: 2, playedSeconds: 60, lastSeen: "2026-11-28T10:00:00Z", online: true, sessionSeconds: 60 }),
    act({ name: "Cy", joins: 1, lastSeen: "2026-11-10T00:00:00Z" }),
  ];
  const rows = seenRows(known, log, new Set(["76561198000000003"]));
  expect(rows.map((r) => r.name)).toEqual(["Brin", "Ash", "Cy", "Wren"]);  // online first, then the newest
  const ash = rows.find((r) => r.name === "Ash")!;
  expect(ash).toMatchObject({ joins: 4, playedSeconds: 7200, firstSeen: Date.parse("2026-11-01T00:00:00Z") / 1000, online: false });
  expect(ash.lastSeen).toBe(Date.parse("2026-11-20T00:00:00Z") / 1000);
  expect(rows.find((r) => r.name === "Brin")!.online).toBe(true);
  expect(rows.find((r) => r.name === "Cy")!.key).toBe("name:Cy");
  expect(rows.find((r) => r.name === "Wren")!.joins).toBeUndefined();  // the log does not know them
});

test("without a log the seen list is the history, and a bad time is zero", () => {
  expect(seenRows([seen("76561198000000001", "Ash", 1, 2)], undefined, new Set()).map((r) => r.name)).toEqual(["Ash"]);
  const r = seenRows([], [act({ name: "Dov", firstSeen: "not a time", lastSeen: null })], new Set());
  expect(r[0]).toMatchObject({ firstSeen: 0, lastSeen: 0 });
});

test("a user group is named by permissions.json's ids, else by the only group with the player's rights", () => {
  const server = [{ name: "Default", rights: "None" }, { name: "Helper", rights: "KickBan, ReceiveExp" }, { name: "Builder", rights: "EditBase, EditWorld, ReceiveExp" }, { name: "Builder 2", rights: "EditBase, EditWorld" }];
  expect(userGroupName({ userGroupId: 4, rights: [] }, { "4": "Moderator" }, server)).toBe("Moderator");
  expect(userGroupName({ userGroupId: 9, rights: ["kickBan"] }, undefined, server)).toBe("Helper");
  expect(userGroupName({ userGroupId: 9, rights: [] }, undefined, server)).toBe("Default");
  expect(userGroupName({ userGroupId: 9, rights: ["editBase", "editWorld"] }, undefined, server)).toBeNull();  // two groups have them: not told apart
  expect(userGroupName({ userGroupId: 9 }, undefined, server)).toBeNull();
  expect(userGroupName({ userGroupId: 9, rights: ["kickBan"] }, undefined, undefined)).toBeNull();
});
