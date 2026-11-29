// One source for the pictures the admin pickers show. Items only: the game ships an icon per item (the launcher's own
// game art has them, made from the user's installed game: docs/kiln/launcher/gameart.md, `icons/<debug name>_icon.webp`,
// a mod's item through `modded/items.json`); it ships no picture per creature, so creatures have none here.
// The host says where the icons are (AdminHost.itemIconsRoot): the Kiln Launcher gives its game art, a web host
// without game art (Kilnwarden on a rented server) gives nothing. Wherever an icon is missing (no host root, an item
// without art, art not made yet) the neutral tile shows instead; nothing is ever fetched from anywhere else.
import { useEffect, useState } from "react";
import { adminHost } from "../../api/admin";

/** The item icons' base URL (ending in "/"), or null where this host has none. */
export function itemIconsRoot(): string | null {
  const root = adminHost().itemIconsRoot?.();
  if (!root) return null;
  return root.endsWith("/") ? root : `${root}/`;
}

/** An item's icon URL under `root` by its debug name; a mod's item through the overlay (debug name -> path). Null for
 *  a name that cannot be a file name. */
export function itemIconUrl(root: string, debug: string, overlay?: Readonly<Record<string, string>> | null): string | null {
  if (!/^[A-Za-z0-9_.-]{1,160}$/.test(debug) || debug.includes("..")) return null;
  const mod = overlay?.[debug];
  if (mod && /^[A-Za-z0-9_./-]+$/.test(mod) && !mod.includes("..") && !mod.startsWith("/")) return root + mod;
  return `${root}icons/${debug}_icon.webp`;
}

// the mod overlay per root (loaded once), and how the root's icons have been doing: after a few failures with no
// success the art is not there, and nothing more is asked of it until the page is loaded again
const overlays = new Map<string, Promise<Record<string, string>>>();
const health = new Map<string, { ok: number; bad: number }>();
const GIVE_UP = 3;

function overlayOf(root: string): Promise<Record<string, string>> {
  let p = overlays.get(root);
  if (!p) {
    p = fetch(`${root}modded/items.json`)
      .then((r) => (r.ok && (r.headers.get("content-type") ?? "").includes("json") ? r.json() : null))
      .then((o) => {
        const out: Record<string, string> = {};
        for (const m of ((o as { items?: { debug?: string; icon?: string | null }[] } | null)?.items ?? [])) if (m.debug && m.icon) out[m.debug] = m.icon;
        return out;
      })
      .catch(() => ({}));
    overlays.set(root, p);
  }
  return p;
}

/** The neutral tile: what an entry without a picture shows. */
export function IconTile({ size = 28 }: { size?: number }) {
  return (
    <svg className="ka-icon ka-icon-none" width={size} height={size} viewBox="0 0 64 64" aria-hidden focusable="false">
      <rect x="4" y="4" width="56" height="56" rx="8" />
      <path d="M22 42l8-10 6 7 4-5 6 8z" />
      <circle cx="26" cy="24" r="4" />
    </svg>
  );
}

/** An item's icon by its debug name; the neutral tile where there is none. */
export function ItemIcon({ name, size = 28 }: { name?: string | null; size?: number }) {
  const root = itemIconsRoot();
  const [overlay, setOverlay] = useState<Record<string, string> | null>(null);
  const [broken, setBroken] = useState<string | null>(null);
  useEffect(() => {
    if (!root) return;
    let live = true;
    void overlayOf(root).then((m) => { if (live) setOverlay(m); });
    return () => { live = false; };
  }, [root]);
  const h = root ? health.get(root) : undefined;
  const down = !!h && h.ok === 0 && h.bad >= GIVE_UP;
  const src = root && name && overlay && !down ? itemIconUrl(root, name, overlay) : null;
  if (!src || broken === src) return <IconTile size={size} />;
  const mark = (ok: boolean) => { const x = health.get(root!) ?? { ok: 0, bad: 0 }; health.set(root!, ok ? { ...x, ok: x.ok + 1 } : { ...x, bad: x.bad + 1 }); };
  return <img className="ka-icon" src={src} alt="" width={size} height={size} loading="lazy" draggable={false} onLoad={() => mark(true)} onError={() => { mark(false); setBroken(src); }} />;
}
