// The Server settings page's user groups (src/pages/servers/serverGroups.ts): a save sends of each group the file has
// only what changed on the page (the backend keeps the rest as the file has it, so a hand edit made in the file while
// the page was open survives), a group added on the page whole and marked new, and a rename finds the file's group
// even as the first edit (BeerdedFury's report: rights reset when the server started; 0.2.0-dev.32.2).
import { expect, test } from "bun:test";
import { groupsToSave, withOriginalNames, type Group } from "../src/pages/servers/serverGroups";

const file: Group[] = [
  { name: "Admin", password: "adm", canKickBan: true, canAccessInventories: true, canEditWorld: true, canEditBase: true, canExtendBase: true, reservedSlots: 2 },
  { name: "Friend", password: "fr", canKickBan: false, canAccessInventories: true, canEditWorld: true, canEditBase: true, canExtendBase: false, reservedSlots: 0 },
];

test("an untouched group sends its name only, a changed one only what changed", () => {
  const rows = withOriginalNames(file).map((g) => (g.name === "Friend" ? { ...g, canEditBase: false, password: "fr2" } : g));
  expect(groupsToSave(rows, file)).toEqual([
    { name: "Admin", originalName: "Admin" },
    { name: "Friend", originalName: "Friend", canEditBase: false, password: "fr2" },
  ]);
  // toggled on and off again: nothing to send
  const back = withOriginalNames(file).map((g) => (g.name === "Admin" ? { ...g, canKickBan: true } : g));
  expect(groupsToSave(back, file)[0]).toEqual({ name: "Admin", originalName: "Admin" });
});

test("a rename as the first edit still names the file's group; a new group goes whole and new", () => {
  const rows = withOriginalNames(file).map((g, i) => (i === 0 ? { ...g, name: "Admins" } : g));
  rows.push({ name: "Group 3", originalName: "", password: "", reservedSlots: 0, canEditWorld: true });
  expect(groupsToSave(rows, file)).toEqual([
    { name: "Admins", originalName: "Admin" },
    { name: "Friend", originalName: "Friend" },
    { name: "Group 3", originalName: "", password: "", reservedSlots: 0, canEditWorld: true },
  ]);
  // rows already edited keep the originalName they have
  expect(withOriginalNames([{ name: "Pals", originalName: "Friend", password: "fr", reservedSlots: 0 }])[0].originalName).toBe("Friend");
});

test("two file groups of one name are matched in turn, like the backend does", () => {
  const twins: Group[] = [{ ...file[1], name: "Twin", password: "a" }, { ...file[1], name: "Twin", password: "b", canKickBan: true }];
  const rows = withOriginalNames(twins).map((g, i) => (i === 1 ? { ...g, name: "Twin 2" } : g));
  expect(groupsToSave(rows, twins)).toEqual([{ name: "Twin", originalName: "Twin" }, { name: "Twin 2", originalName: "Twin" }]);
});
