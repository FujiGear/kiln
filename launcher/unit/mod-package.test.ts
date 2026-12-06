import { expect, test } from "bun:test";
import { readFileSync } from "node:fs";
import { MOD_FILE_EXTENSIONS, takePackFiles } from "../src/shell/modFiles";

const config = JSON.parse(readFileSync(new URL("../src-tauri/tauri.conf.json", import.meta.url), "utf8"));
test("mod association cannot collide with Crucible modpacks", () => {
  const mod = config.bundle.fileAssociations?.find((a: { ext: string[] }) => a.ext.includes("kiln"));
  expect(mod).toBeDefined();
  expect(mod.mimeType).toBe("application/vnd.kiln.mod+zip");
  expect(mod.mimeType).not.toBe("application/vnd.kiln.pack+zip");
  expect(mod.ext).not.toContain("kilnpack");
  expect(config.bundle.fileAssociations.find((a: {ext:string[]}) => a.ext.includes("kilnpack"))?.mimeType).toBe("application/vnd.kiln.pack+zip");
});
test("mod picker offers packages without sending modpacks through Library import", () => {
  expect(MOD_FILE_EXTENSIONS).toContain("kiln");
  expect(MOD_FILE_EXTENSIONS).not.toContain("kilnpack");
  const previews: string[] = [];
  expect(takePackFiles(["mod.KILN", "pack.KILNPACK"], p => previews.push(p))).toEqual(["mod.KILN"]);
  expect(previews).toEqual(["pack.KILNPACK"]);
});
