import { expect, test } from "bun:test";
import { QueryClient, QueryClientProvider } from "@tanstack/react-query";
import { renderToStaticMarkup } from "react-dom/server";
import type { Studio } from "../src/api/commands";
import SettingsTab from "../src/studio/SettingsTab";

test("a manual capture waits for the opening report", () => {
  const studio: Studio = {
    dir: "", mods: [], credits: {}, layerFiles: 0, revision: "one",
    source: { format: 1, kind: "pack-source", id: "test", name: "Test", version: "1", profile: "p",
      mods: {}, overrides: [], visibility: "link" },
  };
  const html = renderToStaticMarkup(<QueryClientProvider client={new QueryClient()}>
    <SettingsTab studio={studio} gameId={null} />
  </QueryClientProvider>);
  expect(html.match(/<button\b[^>]*data-testid="studio-capture"[^>]*>/)?.[0]).toMatch(/\bdisabled\b/);
});
