// (0.2.0-dev.32.14) A server process runs from the folder that the launcher cannot plainly call its own run
// (ServerStatus.stillRunning): the notice says so plainly for each reason, with Stop and Keep running, and both wait
// while an action of the server runs. kiln_manage::server::adopt decides; this is what the page shows.
//   bun test unit/server-still-running.test.tsx
import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import type { StillRunning } from "../src/api/commands";
import { StillRunningView, stillRunningKey } from "../src/pages/servers/StillRunningNotice";
import en from "../src/i18n/en.json";

const view = (still: StillRunning, busy = false) =>
  renderToStaticMarkup(<StillRunningView still={still} busy={busy} onStop={() => {}} onKeep={() => {}} />);
const text = (html: string) => html.replace(/<[^>]+>/g, " ").replace(/&#x27;/g, "'").replace(/\s+/g, " ");

test("each reason has its own plain sentence; an unknown one reads as no record", () => {
  const still = en.servers.still as Record<string, string>;
  for (const why of ["noRecord", "otherProcess", "rights", "hidden"]) {
    expect(stillRunningKey(why)).toBe(`servers.still.${why}`);
    const html = text(view({ pid: 4242, started: null, why }));
    expect(html).toContain(still.title);
    expect(html).toContain(still[why]);
  }
  expect(stillRunningKey("somethingNewer")).toBe("servers.still.noRecord");
});

test("the notice names the process and offers Stop and Keep running", () => {
  const html = view({ pid: 4242, started: "2026-12-03T16:19:00Z", why: "noRecord" });
  expect(html).toContain('role="status"');
  expect(text(html)).toContain("Process 4242, started ");
  const buttons = [...html.matchAll(/<button[^>]*>([^<]*)<\/button>/g)].map((m) => m[1]);
  expect(buttons).toEqual(["Stop", "Keep running"]);
  expect(html).not.toMatch(/<button[^>]*disabled/);
  expect(text(view({ pid: 7, started: null, why: "rights" }))).toContain("Process 7.");
  expect(text(view({ pid: 7, started: "not a date", why: "rights" }))).toContain("Process 7.");
});

test("while an action of the server runs, both buttons wait", () => {
  const html = view({ pid: 4242, started: null, why: "otherProcess" }, true);
  expect([...html.matchAll(/<button[^>]*disabled/g)].length).toBe(2);
});
