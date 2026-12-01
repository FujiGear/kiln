// (0.2.0-dev.32.7) "Kiln Launcher is already running" (src/shell/AlreadyRunning.tsx): the start's screen while another
// Kiln Launcher holds the data folder, never the beta copy's dialog (the owner, 12-01: an older launcher ran hidden and the
// new one showed "The copy from before the beta could not be completed" with Quit only).
import { expect, test } from "bun:test";
import { renderToStaticMarkup } from "react-dom/server";
import type { LauncherHolder } from "../src/api/commands";
import { t } from "../src/i18n";
import { AlreadyRunningBody, AlreadyRunningFooter, peerChoices, peerTitle, type AlreadyRunningActions, type PeerStep } from "../src/shell/AlreadyRunning";

const noop = () => {};
const on: AlreadyRunningActions = { quit: noop, show: noop, close: noop, end: noop, back: noop, retry: noop };
const newer: LauncherHolder = { pid: 4242, version: "0.2.0-dev.32.7", answers: true, canEnd: true };
const older: LauncherHolder = { pid: 4242, version: null, answers: false, canEnd: true };
const olderWindows: LauncherHolder = { pid: 4242, version: null, answers: false, canEnd: false };

const screen = (holders: LauncherHolder[] | undefined, step: PeerStep = "ask", error: string | null = null) =>
  renderToStaticMarkup(<><AlreadyRunningBody holders={holders} step={step} error={error} /><AlreadyRunningFooter holders={holders} step={step} on={on} /></>);
const buttons = (html: string) => [...html.matchAll(/<button[^>]*>(?:<[^>]+>)*([^<]+)</g)].map((m) => m[1]);

test("the title names the other launcher's version when it says it", () => {
  expect(peerTitle(t, [newer])).toBe("Kiln Launcher 0.2.0-dev.32.7 is already running");
  expect(peerTitle(t, [older])).toBe("Kiln Launcher is already running");
  expect(peerTitle(t, [])).toBe("Kiln Launcher is already running");
  expect(peerTitle(t, [newer, { ...newer, pid: 5 }])).toBe("Kiln Launcher is already running");
});

test("what is offered for each kind of holder", () => {
  expect(peerChoices([newer])).toMatchObject({ show: true, close: true, unknown: false });
  expect(peerChoices([older])).toMatchObject({ show: false, close: true, unknown: false });
  expect(peerChoices([])).toMatchObject({ show: false, close: false, unknown: true });
  expect(peerChoices(undefined)).toMatchObject({ unknown: true });
});

test("a launcher that answers: Quit, Show it, Close it and continue; no beta words anywhere", () => {
  const html = screen([newer]);
  expect(buttons(html)).toEqual(["Quit", "Show it", "Close it and continue"]);
  expect(html).toContain("Another Kiln Launcher is using your settings, profiles and mods, so this one waits.");
  expect(html).toContain("hidden or minimised");
  expect(html.toLowerCase()).not.toContain("beta");
});

test("an older launcher cannot be shown, only closed", () => {
  const html = screen([older]);
  expect(buttons(html)).toEqual(["Quit", "Close it and continue"]);
  expect(html).toContain("It is an older launcher, so it cannot be brought forward from here.");
});

test("one that does not answer is ended only after its own confirmation", () => {
  const html = screen([older], "confirmEnd");
  expect(buttons(html)).toEqual(["Back", "End it and continue"]);
  expect(html).toContain("The other launcher does not answer.");
  expect(html).toContain("your saved settings, profiles and mods stay as they are");
});

test("where the system cannot confirm it, the player closes it: Try again, never End it", () => {
  const html = screen([olderWindows], "cannotEnd");
  expect(buttons(html)).toEqual(["Quit", "Try again"]);
  expect(html).not.toContain("End it");
  expect(html).toContain("Close it yourself");
});

test("a holder the system does not name: close it yourself, Try again", () => {
  const html = screen([]);
  expect(buttons(html)).toEqual(["Quit", "Try again"]);
  expect(html).toContain("Kiln cannot tell which program it is.");
});

test("while it closes, and when it stays open", () => {
  expect(screen([newer], "closing")).toContain("Asking the other launcher to close");
  expect(screen([newer], "closing")).toMatch(/<button[^>]*disabled=""[^>]*>Show it/);
  const still = screen([newer], "stillRunning");
  expect(still).toContain("It may be asking you something in its window");
  expect(buttons(still)).toEqual(["Quit", "Show it", "Try again", "Close it and continue"]);
  const notShown = screen([newer], "notShown");
  expect(buttons(notShown)).toEqual(["Quit", "Close it and continue"]);
  expect(screen([newer], "ask", "That launcher no longer holds the data folder.")).toContain('role="alert"');
});

test("no process ids or file names on the screen", () => {
  for (const step of ["ask", "closing", "ending", "confirmEnd", "cannotEnd", "stillRunning", "notShown"] as PeerStep[])
    for (const h of [[newer], [older], [olderWindows], []]) {
      const html = screen(h, step);
      expect(html).not.toContain("4242");
      expect(html).not.toContain(".lock");
    }
});
