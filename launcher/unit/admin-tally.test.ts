// The combat tally's pure parts (src/admin/api/stats-admin.ts; Kilnwarden only).
import { expect, test } from "bun:test";
import { dealt, killsPerDeath, tallyRows, tallyTotals } from "../src/admin/api/stats-admin";
import type { TallyRow, TallyTopic } from "../src/admin/types";

const row = (o: Partial<TallyRow> & { name: string }): TallyRow => ({
  steamId: "1", dealtCreatures: 0, dealtPlayers: 0, taken: 0, kills: 0, playerKills: 0, deaths: 0, since: 1000, ...o,
});

test("damage dealt is creatures plus players; kills per death falls back to the kills of one who never died", () => {
  expect(dealt(row({ name: "a", dealtCreatures: 40, dealtPlayers: 2 }))).toBe(42);
  expect(killsPerDeath(row({ name: "a", kills: 6, playerKills: 2, deaths: 4 }))).toBe(2);
  expect(killsPerDeath(row({ name: "a", kills: 3, playerKills: 1, deaths: 0 }))).toBe(4);
  expect(killsPerDeath(row({ name: "a" }))).toBe(0);
});

test("the totals are the rows' sums", () => {
  const t = tallyTotals([row({ name: "a", dealtCreatures: 10, taken: 5, kills: 1, deaths: 1 }), row({ name: "b", dealtCreatures: 5, dealtPlayers: 7, playerKills: 2 })]);
  expect(t).toEqual({ players: 2, dealtCreatures: 15, dealtPlayers: 7, taken: 5, kills: 1, playerKills: 2, deaths: 1 });
  expect(tallyTotals([])).toMatchObject({ players: 0, dealtCreatures: 0 });
});

test("the live topic's rows win over the fetched ones once it has pushed", () => {
  const fetched = [row({ name: "old" })];
  const topic: TallyTopic = { at: 1, since: 1000, rows: [row({ name: "new" }), row({ name: "newer" })] };
  expect(tallyRows(null, fetched).map((r) => r.name)).toEqual(["old"]);
  expect(tallyRows(topic, fetched).map((r) => r.name)).toEqual(["new", "newer"]);
  expect(tallyRows(null, undefined)).toEqual([]);
  expect(tallyRows({ at: 2, since: 1, rows: [] }, fetched)).toEqual([]);  // a reset pushed an empty table
});
