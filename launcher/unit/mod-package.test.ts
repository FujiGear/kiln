import { expect, test } from "bun:test";
import { readFileSync } from "node:fs";
import { MOD_FILE_EXTENSIONS } from "../src/shell/modFiles";

const config = JSON.parse(readFileSync(new URL("../src-tauri/tauri.conf.json", import.meta.url), "utf8"));
test("mod association cannot collide with Crucible modpacks", () => {
  const mod = config.bundle.fileAssociations?.find((a: { ext: string[] }) => a.ext.includes("kiln"));
  expect(mod).toBeDefined();
  expect(mod.mimeType).toBe("application/vnd.kiln.mod+zip");
  expect(mod.mimeType).not.toBe("application/vnd.kiln.pack+zip");
  expect(mod.ext).not.toContain("kilnpack");
});
test("mod picker offers packages without sending modpacks through Library import", () => {
  expect(MOD_FILE_EXTENSIONS).toContain("kiln");
  expect(MOD_FILE_EXTENSIONS).not.toContain("kilnpack");
  const drop = readFileSync(new URL("../src/shell/drop.tsx", import.meta.url), "utf8");
  expect(drop).toContain('/\\.kilnpack$/i');
  expect("mod.kiln").not.toMatch(/\.kilnpack$/i);
  expect("pack.KILNPACK").toMatch(/\.kilnpack$/i);
});
