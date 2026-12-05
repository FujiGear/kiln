import { afterEach, expect, spyOn, test } from "bun:test";
import { QueryClient, QueryClientProvider } from "@tanstack/react-query";
import * as queries from "@tanstack/react-query";
import * as routing from "react-router-dom";
import * as api from "../src/api/commands";
import { usePlayControl } from "../src/shell/play";
import * as virtual from "@tanstack/react-virtual";
import { renderToStaticMarkup } from "react-dom/server";
import { MemoryRouter } from "react-router-dom";
import { readdirSync, readFileSync } from "node:fs";
import type { GameInstall, InstallReceipt, InstallState, RuntimeBundle } from "../src/api/commands";
import { qk, useGameSel, useRuntimeChanges } from "../src/api/hooks";
import RuntimePage from "../src/pages/RuntimePage";
import * as runtimeChange from "../src/shell/runtimeChange";
import { useToasts } from "../src/ui";
import { t } from "../src/i18n";

const game = { id: "repair-game", kind: "client", platform: "windows", path: "/fixture/game", exe: "enshrouded.exe" } as GameInstall;
const receipt: InstallReceipt = { format: 1, installId: game.id, installed: "2026-12-05T12:00:00Z", side: "client",
  runtime: { version: "0.2.0-dev+repair", components: ["core"] }, files: [], replaced: [] };
const bundle: RuntimeBundle = { version: receipt.runtime.version, kiln: "0.2.0-dev", file: "/fixture/bundle.zip", sha256: "test",
  created: null, sides: ["client"], components: ["core"], parts: [{ name: "core", sides: ["client"], default: true }] };
const clients: QueryClient[] = [];
let table: ReturnType<typeof spyOn> | undefined;

afterEach(() => {
  table?.mockRestore();
  clients.splice(0).forEach((c) => c.clear());
  useToasts.setState({ items: [] });
});

function render(over: Partial<InstallState> = {}, options: { running?: boolean; steamUpdating?: boolean; available?: boolean; repair?: boolean } = {}, content = <RuntimePage />) {
  // The table is virtualized against a browser viewport; expose its one bundle row during server rendering.
  table = spyOn(virtual, "useVirtualizer").mockReturnValue({ getTotalSize: () => 50, getVirtualItems: () => [{ index: 0, start: 0 }] } as never);
  const qc = new QueryClient({ defaultOptions: { queries: { retry: false, staleTime: Infinity, gcTime: Infinity } } });
  clients.push(qc);
  const runtime: InstallState = { installed: true, receipt, proxy: null, modified: [], missingFiles: [], upgradeAvailable: null, ...over };
  qc.setQueryData(qk.games, [game]);
  qc.setQueryData(qk.settings, { defaultGameId: game.id });
  qc.setQueryData(qk.gameStatus(game.id), { running: false, steamUpdating: false, ...options, runtime });
  qc.setQueryData(qk.launchState(game.id), { boot: null, stale: true });
  qc.setQueryData(qk.runtimeStatus(game.id), runtime);
  qc.setQueryData(qk.runtimeList, options.available === false ? [] : [bundle]);
  return renderToStaticMarkup(<QueryClientProvider client={qc}><MemoryRouter initialEntries={[options.repair ? "/runtime?repair=1" : "/runtime"]}>{content}</MemoryRouter></QueryClientProvider>);
}

const repairButtons = (html: string) => [...html.matchAll(/<button\b([^>]*)>Repair<\/button>/g)].map((m) => m[1]);

for (const file of ["dinput8.dll", "kiln/kiln-core.dll"]) test(`changed ${file} offers Repair on both the banner and installed bundle row`, () => {
  const buttons = repairButtons(render({ modified: [file] }));
  expect(buttons).toHaveLength(2);
  expect(buttons.every((b) => !b.includes("disabled"))).toBe(true);
});

test("missing files still offer Repair, while missing parts alone offer Reinstall", () => {
  expect(repairButtons(render({ modified: ["dinput8.dll"], missingFiles: ["dinput8.dll"] }))).toHaveLength(2);
  table?.mockRestore();
  const html = render({ missingParts: ["emf"] });
  expect(html.match(/>Reinstall<\/button>/g)).toHaveLength(2);
});

test("an intact installed bundle stays disabled and does not offer Repair", () => {
  const html = render();
  expect(repairButtons(html)).toHaveLength(0);
  expect(html).toMatch(/<button[^>]*disabled=""[^>]*>Installed<\/button>/);
});

for (const hold of [{ running: true }, { steamUpdating: true }]) test(`Repair waits while ${Object.keys(hold)[0]}`, () => {
  const buttons = repairButtons(render({ modified: ["dinput8.dll"] }, hold));
  expect(buttons).toHaveLength(2);
  expect(buttons.every((b) => b.includes("disabled"))).toBe(true);
});

test("Repair waits for an existing runtime change", () => {
  // Zustand's server snapshot reads the store's initial state, not its current state.
  const initial = useRuntimeChanges.getInitialState(), last = initial.last;
  initial.last = { [game.id]: { what: "Repair", version: bundle.version, taskId: null, state: "running", error: null, at: 0 } };
  try {
    const buttons = repairButtons(render({ modified: ["dinput8.dll"] }));
    expect(buttons).toHaveLength(2);
    expect(buttons.every((b) => b.includes("disabled"))).toBe(true);
  } finally { initial.last = last; }
});

test("without the installed bundle the Changed banner does not offer an unusable Repair", () => {
  expect(repairButtons(render({ modified: ["dinput8.dll"] }, { available: false }))).toHaveLength(0);
});

test("a blocked repair shows the reason without any reinstall shortcut, even with missing files or parts", () => {
  const reason = "Another file already occupies xinput9_1_0.dll";
  const html = render({ modified: ["dinput8.dll", "kiln/test.dll"], missingFiles: ["kiln/test.dll"], missingParts: ["emf"], repairBlocked: reason });
  expect(html).toContain(reason);
  expect(repairButtons(html)).toHaveLength(0);
  expect(html).not.toContain(">Reinstall</button>");
});

test("the refusal's Runtime link focuses Repair on the Changed banner", () => {
  const buttons = repairButtons(render({ modified: ["dinput8.dll"] }, { repair: true }));
  expect(buttons.filter((b) => b.includes("autofocus"))).toHaveLength(1);
});

test("a mixed missing/changed report focuses only one Repair action", () => {
  const buttons = repairButtons(render({ modified: ["dinput8.dll", "kiln/kiln-core.dll"], missingFiles: ["kiln/kiln-core.dll"] }, { repair: true }));
  expect(buttons).toHaveLength(3);
  expect(buttons.filter((b) => b.includes("autofocus"))).toHaveLength(1);
});

test("Play's refusal shortcut opens Repair for the game whose start was refused, without retrying Play", () => {
  let fail!: (e: unknown, vars: { gameId: string; req: { mode: "profile" } }) => void;
  const mutation = spyOn(queries, "useMutation").mockImplementation((options) => {
    fail = (options as unknown as { onError: typeof fail }).onError;
    return { mutate: () => { throw new Error("Repair must not start the game"); } } as never;
  });
  const visits: string[] = [];
  const nav = spyOn(routing, "useNavigate").mockReturnValue(((to: string) => { visits.push(to); }) as never);
  const select = spyOn(useGameSel.getState(), "setGameId").mockImplementation(() => {});
  const end = spyOn(api, "launchEnd").mockResolvedValue(null);
  function Control() { usePlayControl(); return null; }
  try {
    render({}, {}, <Control />);
    fail({ code: "refused", message: "UAL replaced Kiln", detail: { ualOverProxy: true } }, { gameId: "original-game", req: { mode: "profile" } });
    expect(end).toHaveBeenCalledWith("original-game");
    const notices = useToasts.getState().items;
    expect(notices).toHaveLength(1);
    expect(notices[0].actions?.[0].label).toBe(t("runtime.repair"));
    notices[0].actions![0].onClick();
    expect(select).toHaveBeenCalledWith("original-game");
    expect(visits).toEqual(["/runtime?repair=1"]);
  } finally { mutation.mockRestore(); nav.mockRestore(); select.mockRestore(); end.mockRestore(); }
});

test("UAL-over-proxy refusal keeps its explanation and offers a direct Repair action", () => {
  let opened = 0;
  const e = { code: "refused", message: "Repair Kiln on the Runtime page; Ultimate ASI Loader is kept.", detail: { ualOverProxy: true } };
  expect(runtimeChange.notifyRuntimeRepair(e, () => { opened++; })).toBe(true);
  const notice = useToasts.getState().items.at(-1)!;
  expect(notice.kind).toBe("err");
  expect(notice.title).toBe(e.message);
  expect(notice.persistent).toBe(true);
  expect(notice.actions?.map((a) => a.label)).toEqual([t("runtime.repair")]);
  expect(opened).toBe(0);
  notice.actions![0].onClick();
  expect(opened).toBe(1);
});

test("other errors do not get a Repair shortcut based on their text or a malformed detail", () => {
  for (const e of [null, "Repair Kiln", { code: "refused", message: "Repair Kiln" },
    { code: "internal", message: "failure", detail: { ualOverProxy: true } },
    { code: "refused", message: "slot occupied", detail: { ualOverProxy: true, repairBlocked: true } },
    { code: "refused", message: "failure", detail: { ualOverProxy: "true" } }])
    expect(runtimeChange.notifyRuntimeRepair(e, () => { throw new Error("not a repair refusal"); })).toBe(false);
  expect(useToasts.getState().items).toHaveLength(0);
});

test("the reused Repair and Reinstall labels exist in every locale", () => {
  const dir = new URL("../src/i18n/", import.meta.url);
  const locales = readdirSync(dir).filter((f) => f.endsWith(".json"));
  expect(locales).toHaveLength(11);
  for (const f of locales) {
    const words = JSON.parse(readFileSync(new URL(f, dir), "utf8"));
    expect(words.runtime.repair, f).toBeString();
    expect(words.runtime.repair.length, f).toBeGreaterThan(0);
    expect(words.runtime.reinstall, f).toBeString();
  }
});
