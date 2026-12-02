import { expect, test } from "bun:test";
import { readFileSync } from "node:fs";
import { renderToStaticMarkup } from "react-dom/server";
import { QueryClient, QueryClientProvider } from "@tanstack/react-query";
import { DatapackFiles, DatapackHost } from "../src/shell/DatapackHost";
import { flatten } from "../src/i18n/format";
import en from "../src/i18n/en.json";

const source = readFileSync(new URL("../src/shell/DatapackHost.tsx", import.meta.url), "utf8");
const english = flatten(en);

test("the review exposes both exact staged files as escaped read-only text", () => {
  expect(source).toContain("kiln.mod.json");
  expect(source).toContain("content/changes.json");
  expect(source).toContain("{pack.manifest}");
  expect(source).toContain("{pack.changes}");
  expect(source).not.toMatch(/dangerouslySetInnerHTML|contentEditable|<textarea/);
  const manifest = '{"name":"<script>alert(1)</script>","side":"both","boot":true}';
  const changes = '{"comment":"<img src=x onerror=alert(2)>","recipes":{}}';
  const html = renderToStaticMarkup(<DatapackFiles pack={{ manifest, changes }} />);
  expect(html).toContain("kiln.mod.json");
  expect(html).toContain("content/changes.json");
  const escape = (s: string) => s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(/"/g, "&quot;").replace(/'/g, "&#x27;");
  expect(html).toContain(escape(manifest));
  expect(html).toContain(escape(changes));
  expect(html).not.toMatch(/<script|<img|<input|<textarea|contenteditable/);
  expect(html.match(/<pre\b/g)).toHaveLength(2);
});

test("a link only queues a review; Add remains an explicit button action", () => {
  const html = renderToStaticMarkup(<QueryClientProvider client={new QueryClient()}><DatapackHost /></QueryClientProvider>);
  expect(html).toBe("");
  expect(source.match(/api\.datapackAdd\(/g)).toHaveLength(1);
  expect(source).toContain("onClick={() => void add()}");
  expect(source).toContain('failure.code === "conflict"');
  expect(source).toContain("target.refetch()");
});

test("all literal and dynamic data-pack review translation keys exist in English", () => {
  const keys = [...source.matchAll(/t\("(datapackImport\.[^"]+)"/g)].map((m) => m[1]);
  for (const key of [...keys, ...["active", "resume", "new", "library", "adding", "saveToLibrary", "update", "add"].map((k) => `datapackImport.${k}`)]) {
    expect(english[key], key).toBeString();
  }
});
