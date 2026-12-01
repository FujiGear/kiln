// The Live settings file of an EML, XHL or ShroudForge mod (0.2.0-dev.32.3; HadToRegister via support: his Workshop Speed
// ran at 2 from the game folder's config.txt while the Library's said 20). The block says where the file the game reads
// is in plain words (the full path on hover), whether it differs from the package's with the changed keys side by side,
// and offers the gold "Use the package's default" (never for a Library-run mod, which stays as imported), plus "Put mine
// back" for a copy Kiln kept.
import { expect, test } from "bun:test";
import { QueryClient, QueryClientProvider } from "@tanstack/react-query";
import { renderToStaticMarkup } from "react-dom/server";
import type { LiveConfig } from "../src/api/commands";
import { LiveConfigCard } from "../src/components/EngineSettings";

const cfg = (more: Partial<LiveConfig> = {}): LiveConfig => ({
  file: "config.txt", live: "/games/Enshrouded/mods/xhl-workshop-speed-20x/config.txt", present: true,
  library: "/data/library/eml/xhl-workshop-speed-20x/1.1.0+ffdeb0d1/config.txt", differs: true, keyed: true,
  changedKeys: [{ key: "multiplier", live: "2", default: "20" }, { section: "Extra", key: "radius", live: null, default: "15" }],
  mtime: 1_763_078_398, owner: "kiln", ...more,
});
const render = (c: LiveConfig, blocked: string | null = null) => renderToStaticMarkup(
  <QueryClientProvider client={new QueryClient()}>
    <LiveConfigCard c={c} kind="eml" id="xhl-workshop-speed-20x" profileId="my-mods" gameId="client-steam" blocked={blocked} onChanged={() => {}} />
  </QueryClientProvider>);

test("Kiln's copy that differs: where it is, the changed keys as yours vs the package's, and the gold reset", () => {
  const html = render(cfg());
  expect(html).toContain("Live settings file");
  expect(html).toContain("Game folder, in Kiln&#x27;s copy");
  expect(html).toContain('title="/games/Enshrouded/mods/xhl-workshop-speed-20x/config.txt"');
  // the path names the mod's folder (an id): hover text only, never shown
  expect(html).not.toMatch(/>[^<]*\/games\/Enshrouded\//);
  expect(html).toContain("Differs from the package");
  expect(html).toContain(">Yours<");
  expect(html).toContain(">Package default<");
  expect(html).toMatch(/data-live-key="multiplier".*>2<.*>20</);
  expect(html).toMatch(/data-live-key="radius".*Extra.*not set.*>15</);
  expect(html).toContain("k-btn-gold");
  expect(html).toContain("Use the package&#x27;s default");
  expect(html).toContain(">Open config.txt</button>");
});

test("the same values: a quiet badge, no key list and no reset", () => {
  const html = render(cfg({ differs: false, changedKeys: [] }));
  expect(html).toContain("Same as the package");
  expect(html).not.toContain("data-live-key");
  expect(html).not.toContain("k-btn-gold");
});

test("a Library-run mod is read-only; a file without key = value lines says it cannot list the differences", () => {
  const lib = render(cfg({ owner: "library", differs: false, changedKeys: [], live: "/data/library/eml/x/1.0.0+abcd/config.ini", file: "config.ini" }));
  expect(lib).toContain("Kiln&#x27;s Library (the game reads this copy)");
  expect(lib).toContain("data-live-readonly");
  expect(lib).not.toMatch(/>[^<]*\/data\/library\//);
  expect(lib).not.toContain("k-btn-gold");
  const free = render(cfg({ keyed: false, changedKeys: [] }));
  expect(free).toContain("data-live-unkeyed");
  expect(free).toContain("k-btn-gold");
});

test("the player's own folder says so; the reset waits while the game runs; a kept copy can be put back", () => {
  const own = render(cfg({ owner: "own", kept: "config.txt.kept-1", keptAt: 1_763_078_398 }), "Close the game before editing engine settings.");
  expect(own).toContain("Game folder, in your own folder");
  expect(own).toMatch(/<button[^>]*k-btn-gold[^>]*disabled/);
  expect(own).toContain("Close the game before editing engine settings.");
  expect(own).toContain('data-live-kept="config.txt.kept-1"');
  expect(own).toContain("Put mine back");
  const missing = render(cfg({ present: false, changedKeys: [], keyed: false }));
  expect(missing).toContain("data-live-missing");
  expect(missing).not.toContain(">Open config.txt</button>");
});
