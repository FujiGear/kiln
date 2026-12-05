import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import type { SchemaSnapshot, SnapshotEntry } from "../src/api/shared";
import { SchemaForm } from "../src/ui/SchemaForm";

const entry = (path: string, extra: Partial<SnapshotEntry> = {}): SnapshotEntry => ({
  path, type: "int", comment: null, default: 1, requiresRestart: false, synced: false, ...extra,
});
const section = (path: string, comment: string | null = null) => ({ path, comment, synced: false });
const snapshot = (sections: SchemaSnapshot["sections"], entries: SnapshotEntry[]): SchemaSnapshot => ({
  format: 1, source: "kiln", file: "shaper.json", valueFormat: "jsonc", id: "shaper", mod: "shaper",
  modVersion: null, kind: "server", written: null, kiln: null, sections, entries,
});
const render = (schema: SchemaSnapshot, filter?: string) => renderToStaticMarkup(
  <SchemaForm schema={schema} values={{}} filter={filter} onChange={() => { throw new Error("render must not commit"); }} />,
);
const titles = (html: string) => [...html.matchAll(/class="k-sform-section-title">([^<]*)<\/span>/g)].map((m) => m[1]);
const labels = (html: string) => [...html.matchAll(/<label[^>]*>([^<]*)<\/label>/g)].map((m) => m[1]);

const tiers = ["admin", "trusted", "builder", "limited"];
const tierNames = ["Admin", "Trusted", "Builder", "Limited"];
const settings = ["digRadius", "buildRadius", "limits"];
const settingNames = ["Dig Radius", "Build Radius", "Limits"];
const nested = snapshot(
  [section("tuning"), ...tiers.flatMap((tier) => [
    section(`tuning.${tier}`, `Settings for ${tier}`),
    ...settings.map((setting) => section(`tuning.${tier}.${setting}`, `Help for ${tier} ${setting}`)),
  ])],
  tiers.flatMap((tier) => settings.flatMap((setting) => [
    entry(`tuning.${tier}.${setting}.override`, { type: "bool", default: false }),
    entry(`tuning.${tier}.${setting}.value`),
  ])),
);

test("three-level Shaper sections with identical leaf names have unique titles containing their tier", () => {
  const html = render(nested);
  const headings = titles(html);
  expect(headings).toHaveLength(tiers.length * settings.length);
  expect(new Set(headings).size).toBe(headings.length);
  expect(headings).toEqual(tierNames.flatMap((tier) => settingNames.map((setting) => `Tuning · ${tier} · ${setting}`)));
  for (const [i, tier] of tiers.entries()) {
    expect(headings.slice(i * settings.length, (i + 1) * settings.length).every((title) => title.includes(tierNames[i]))).toBe(true);
    for (const setting of settings) expect(html).toContain(`Help for ${tier} ${setting}`);
  }
  // The context belongs in the section title, not every Override / Value row.
  expect(labels(html)).toEqual(tiers.flatMap(() => settings.flatMap(() => ["Override", "Value"])));
});

test("filtered nested sections keep their tier context without relying on an empty parent heading", () => {
  const html = render(nested, "digRadius");
  expect(titles(html)).toEqual(tierNames.map((tier) => `Tuning · ${tier} · Dig Radius`));
  expect(new Set(titles(html)).size).toBe(tiers.length);
  expect(labels(html)).toEqual(tiers.flatMap(() => ["Override", "Value"]));
});

test("flat configs retain their existing headings, comments, and field labels", () => {
  const flat = snapshot(
    [section("stack_limits", "Stack limits"), section("chatHistory", "Chat history settings")],
    [entry("enabled", { type: "bool", default: true }), entry("stack_limits.maxStacks"), entry("chatHistory.line-count")],
  );
  const html = render(flat);
  expect(titles(html)).toEqual(["Stack limits", "Chat History"]);
  expect(labels(html)).toEqual(["Enabled", "Max Stacks", "Line count"]);
  expect(html).toContain('<span class="k-sform-section-title">Stack limits</span><span class="k-hint">Stack limits</span>');
  expect(html).toContain('<span class="k-sform-section-title">Chat History</span><span class="k-hint">Chat history settings</span>');
  expect(html).not.toContain(" · ");
  expect(titles(render(snapshot([], flat.entries)))).toEqual([]);
  expect(labels(render(snapshot([], flat.entries)))).toEqual(labels(html));
});
