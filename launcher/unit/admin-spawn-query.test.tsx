// Exercise the Spawn page's real query key and the options useAdminQuery forwards, without a DOM or server.
import { afterEach, expect, test } from "bun:test";
import { QueryClient, QueryClientProvider, QueryObserver, type QueryObserverOptions } from "@tanstack/react-query";
import { renderToStaticMarkup } from "react-dom/server";
import { StaticRouter } from "react-router-dom";
import AdminSpawnPage from "../src/admin/pages/AdminSpawnPage";
import type { EnemiesResult } from "../src/admin/types";
import { AdminProvider, useAdminHub, type AdminPos } from "../src/api/admin";
import type { KilnError } from "../src/api/shared";
import { t } from "../src/i18n";

const SERVER = "spawn-query-test";
const clients: QueryClient[] = [];
const previous: EnemiesResult = { near: [], catalog: [{ guid: "wolf", name: "Wolf", seen: 2 }], total: 2 };

function client() {
  const qc = new QueryClient({ defaultOptions: { queries: { retry: false, gcTime: Infinity } } });
  clients.push(qc);
  return qc;
}

afterEach(() => {
  for (const qc of clients.splice(0)) qc.clear();
  useAdminHub.getInitialState().conns = {};
  useAdminHub.setState({ conns: {} });
});

/** Server rendering creates the same query/options as a live page, but does not fetch or acquire a connection. */
function pageQuery(qc: QueryClient, pos?: AdminPos, identity: { player?: number; server?: string; session?: string } = {}) {
  const serverId = identity.server ?? SERVER;
  // Zustand's server snapshot reads its initial state instead of the live store.
  useAdminHub.getInitialState().conns = { [serverId]: {
    serverId, status: "ready", want: "auto", error: null,
    session: { session: identity.session ?? "test-session", serverId, transport: "ws", ops: ["enemies", "spawn"], topics: [], kiln: null, server: {} },
    state: { clock: 1, kiln: "test", ready: true, players: [{ entity: identity.player ?? 1, name: "Player", admin: true, permissions: "admin", pos }] },
    stateSeq: 1, stateAt: 1, connectedAt: 1, attempt: 0, retryAt: null, gaps: 0,
  } };
  useAdminHub.setState({ conns: useAdminHub.getInitialState().conns });
  const html = renderToStaticMarkup(
    <QueryClientProvider client={qc}>
      <StaticRouter location="/"><AdminProvider serverId={serverId}><AdminSpawnPage /></AdminProvider></StaticRouter>
    </QueryClientProvider>,
  );
  // Find the latest key, not an older cell still in the cache.
  const latest = qc.getQueryCache().getAll().filter((q) => q.queryKey[1] === serverId && q.queryKey[2] === "enemies").at(-1)!;
  return { html, key: latest.queryKey, options: latest.options as QueryObserverOptions<EnemiesResult, KilnError> };
}

test("small horizontal movement, jumping and falling keep the Spawn query key on a 16 m grid", () => {
  const qc = client();
  const first = pageQuery(qc, { x: 160.1, y: 64.1, z: -320.1 });
  expect(first.html).toContain(t("admin.spawn.notScanned"));
  for (const pos of [
    { x: 160.3, y: 67.2, z: -320.4 },
    { x: 159.9, y: 62.8, z: -319.9 },
  ]) {
    expect(pageQuery(qc, pos).key).toEqual(first.key);
  }
  expect(first.key[3]).toEqual({ near: { x: 160, y: 64, z: -320 }, radius: 80 + 8 * Math.sqrt(3) });
  expect(first.options.refetchInterval).toBe(15_000);
  expect(pageQuery(qc, { x: 180, y: 64, z: -320 }).key).not.toEqual(first.key);
});

test("the snapped scan covers the full 80 m sphere around every corner of a 3D cell", () => {
  for (const dx of [-7.999, 7.999]) for (const dy of [-7.999, 7.999]) for (const dz of [-7.999, 7.999]) {
    const pos = { x: 160 + dx, y: 64 + dy, z: -320 + dz };
    const { key } = pageQuery(client(), pos);
    const { near, radius } = key[3] as { near: AdminPos; radius: number };
    const error = Math.hypot(pos.x - near.x, pos.y - near.y, pos.z - near.z);
    // The enemy furthest from the snapped centre is 80 m farther out along the snap error.
    const enemy = {
      x: pos.x + 80 * (pos.x - near.x) / error,
      y: pos.y + 80 * (pos.y - near.y) / error,
      z: pos.z + 80 * (pos.z - near.z) / error,
    };
    expect(Math.hypot(enemy.x - pos.x, enemy.y - pos.y, enemy.z - pos.z)).toBeCloseTo(80);
    expect(Math.hypot(enemy.x - near.x, enemy.y - near.y, enemy.z - near.z)).toBeLessThanOrEqual(radius);
  }
});

test("crossing grid cells keeps the previous seen rows instead of flashing Not scanned yet", async () => {
  const qc = client();
  const first = pageQuery(qc, { x: 160, y: 64, z: -320 });
  qc.setQueryData(first.key, previous);
  let resolve!: (data: EnemiesResult) => void;
  const pending = new Promise<EnemiesResult>((done) => { resolve = done; });
  const observer = new QueryObserver(qc, { ...first.options, staleTime: Infinity, queryFn: () => pending });
  const results: (EnemiesResult | undefined)[] = [];
  const unsubscribe = observer.subscribe((r) => results.push(r.data));
  try {
    expect(observer.getCurrentResult().data?.catalog).toEqual(previous.catalog);
    const moved = pageQuery(qc, { x: 180, y: 64, z: -320 });
    expect(moved.key).not.toEqual(first.key);
    observer.setOptions({ ...moved.options, staleTime: Infinity, queryFn: () => pending });
    const loading = observer.getCurrentResult();
    expect(loading.isFetching).toBe(true);
    // The page's rows and its notScanned branch both use seen.data: it must never become undefined.
    expect(loading.data?.catalog).toEqual(previous.catalog);
    expect(loading.isPlaceholderData).toBe(true);
    expect(qc.getQueryData(moved.key)).toBeUndefined(); // previous rows are not cached as the new cell's answer

    const nextCell = pageQuery(qc, { x: 200, y: 64, z: -320 });
    observer.setOptions({ ...nextCell.options, staleTime: Infinity, queryFn: () => pending });
    expect(observer.getCurrentResult().data?.catalog).toEqual(previous.catalog);
    const refreshed = observer.refetch();
    const next: EnemiesResult = { near: [], catalog: [{ guid: "boar", name: "Boar", seen: 1 }], total: 1 };
    resolve(next);
    await refreshed;
    expect(observer.getCurrentResult().data?.catalog).toEqual(next.catalog);
    expect(observer.getCurrentResult().isPlaceholderData).toBe(false);
    expect(results.length).toBeGreaterThan(0);
    expect(results.every((data) => data !== undefined)).toBe(true);
  } finally {
    unsubscribe();
    observer.destroy();
  }
});

test.each([
  ["player", { player: 2 }],
  ["server", { server: "other-spawn-server" }],
  ["session", { session: "new-session" }],
] as const)("changing %s does not present the previous scan as current", async (_name, identity) => {
  const qc = client();
  const first = pageQuery(qc, { x: 160, y: 64, z: -320 });
  qc.setQueryData(first.key, previous);
  let resolve!: (data: EnemiesResult) => void;
  const pending = new Promise<EnemiesResult>((done) => { resolve = done; });
  const observer = new QueryObserver(qc, { ...first.options, staleTime: Infinity, queryFn: () => pending });
  const unsubscribe = observer.subscribe(() => {});
  try {
    expect(observer.getCurrentResult().data?.catalog).toEqual(previous.catalog);
    const changed = pageQuery(qc, { x: 480, y: 64, z: -320 }, identity);
    observer.setOptions({ ...changed.options, staleTime: Infinity, queryFn: () => pending });
    expect(observer.getCurrentResult().isFetching).toBe(true);
    expect(observer.getCurrentResult().data).toBeUndefined();
    expect(observer.getCurrentResult().isPlaceholderData).toBe(false);
    const refreshed = observer.refetch();
    const next: EnemiesResult = { near: [], catalog: [{ guid: "boar", name: "Boar", seen: 1 }], total: 1 };
    resolve(next);
    await refreshed;
    expect(observer.getCurrentResult().data).toEqual(next);
  } finally {
    unsubscribe();
    observer.destroy();
  }
});
