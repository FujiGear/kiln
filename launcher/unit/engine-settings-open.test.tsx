// The Settings window's "Open <file>" button (sosmic, 0.2.0-dev.31.25): it opens the file the engine reads once it is
// there (`openFile`), else a plain line; ShroudForge's Library copy is never offered. Since 0.2.0-dev.32.1 (kiln#164
// follow-up: it showed the file in Dolphin) a "Show in folder" button beside it does that.
import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import { SettingsFileOpen } from "../src/components/EngineSettings";
import type { EngineSettings } from "../src/api/commands";

const st = (more: Partial<EngineSettings> = {}): EngineSettings => ({
  kind: "shroudtopia", id: "Fly Mode", format: "shroudtopia.json", file: "/data/profiles/p1/config/shroudtopia/shroudtopia.json",
  schema: { type: "object", properties: {} }, values: {}, note: null, ...more,
});
const sf = (more: Partial<EngineSettings> = {}): EngineSettings => ({
  kind: "shroudforge", id: "better-chests", format: "extended.mod.json", file: "/data/library/shroudforge/better-chests/1.0.0+abcd/extended.mod.json",
  schema: { type: "object", properties: {} }, values: {}, note: null, ...more,
});
const render = (s: EngineSettings) => renderToStaticMarkup(<SettingsFileOpen s={s} />);

test("shroudtopia.json: an Open button once it exists, else a plain line", () => {
  const open = render(st({ openFile: "/data/profiles/p1/config/shroudtopia/shroudtopia.json" }));
  expect(open).toContain("<button");
  expect(open).toContain("Open shroudtopia.json");
  expect(open).toContain(">Show in folder</button>");
  expect(open.match(/<button/g)?.length).toBe(2);
  const missing = render(st());
  expect(missing).not.toContain("<button");
  expect(missing).toContain("shroudtopia.json doesn&#x27;t exist yet");
});

test("ShroudForge: the game's copy opens; the Library copy is never offered", () => {
  const game = render(sf({ file: "/game/mods/better-chests/extended.mod.json", openFile: "/game/mods/better-chests/extended.mod.json" }));
  expect(game).toContain("Open extended.mod.json");
  expect(game).toContain(">Show in folder</button>");
  const library = render(sf());
  expect(library).not.toContain("<button");
  expect(library).not.toContain("Show in folder");
  expect(library).toContain("isn&#x27;t in the game&#x27;s mods folder yet");
});

test("kinds without a settings file show nothing", () => {
  expect(render({ ...st(), kind: "emf", format: "none", file: null })).toBe("");
});
