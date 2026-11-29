// The player picker (src/admin/pick/PlayerPicker.tsx: a player by SteamID64 from everyone the server knows) and the
// permission node picker (pick/NodePicker.tsx): their rows, and what counts as a raw id.
//   bun test unit/admin-player-picker.test.tsx
import { expect, test } from "bun:test";
import { nodeOptions } from "../src/admin/pick/NodePicker";
import { playerOptions, rawSteamId, type KnownPlayer } from "../src/admin/pick/PlayerPicker";
import { rankOptions } from "../src/admin/pick/logic";

const PEOPLE: KnownPlayer[] = [
  { steamId: "76561198000000555", name: "Maren", lastSeen: 100 },
  { steamId: "76561198000000101", name: "Brannoc", online: true },
  { steamId: "76561198000000777", name: "", lastSeen: 50 },
  { steamId: "76561198000000102", name: "Ysolde", online: true },
];

test("players: who is in the world first, then who was seen, by name; the SteamID in small text", () => {
  const o = playerOptions(PEOPLE);
  expect(o.map((x) => [x.group, x.name, x.id])).toEqual([
    ["In the world", "Brannoc", "76561198000000101"],
    ["In the world", "Ysolde", "76561198000000102"],
    ["Seen before", "Maren", "76561198000000555"],
    ["Seen before", "Unknown", "76561198000000777"],
  ]);
  expect(o[0].tags?.map((g) => g.label)).toEqual(["online"]);
  expect(o[2].tags).toEqual([]);
  // found by name or by a part of the id; some left out (a zone's owners, a team's members)
  expect(rankOptions(o, "ysol").map((x) => x.name)).toEqual(["Ysolde"]);
  expect(rankOptions(o, "000555").map((x) => x.name)).toEqual(["Maren"]);
  expect(playerOptions(PEOPLE, ["76561198000000101"]).map((x) => x.name)).toEqual(["Ysolde", "Maren", "Unknown"]);
  // the same player twice (online and in the history): once, online
  expect(playerOptions([...PEOPLE, { steamId: "76561198000000101", name: "Brannoc (old)" }]).filter((x) => x.id === "76561198000000101").length).toBe(1);
});

test("a pasted SteamID64 is taken as it is; anything else is not an id", () => {
  expect(rawSteamId(" 76561198000000555 ")).toBe("76561198000000555");
  expect(rawSteamId("7656119800000055")).toBeNull();
  expect(rawSteamId("Maren")).toBeNull();
});

test("permission nodes: the registered ones with what they do, a mod's whole set, and everything", () => {
  const o = nodeOptions([
    { node: "claims.command.claim", level: "everyone", description: "Claim the land you stand on", owner: "claims" },
    { node: "kiln.admin.use", level: "admin", description: "Use the dashboard" },
  ], { everyNodeOf: (mod) => `every node of ${mod}`, everyNode: "every node" });
  expect(o.map((x) => [x.id, x.sub])).toEqual([
    ["claims.command.claim", "Claim the land you stand on"],
    ["kiln.admin.use", "Use the dashboard"],
    ["claims.*", "every node of claims"],
    ["kiln.*", "every node of kiln"],
    ["*", "every node"],
  ]);
  expect(o[1].tags?.map((g) => g.label)).toEqual(["admin"]);
  expect(rankOptions(o, "claim").map((x) => x.id)).toEqual(["claims.command.claim", "claims.*"]);
});
