// One source for the pictures the admin pickers show.
// Items: the game ships an icon per item. The host says where the icons are (AdminHost.itemIconsRoot): the Kiln
// Launcher gives its own game art, made from the user's installed game (docs/kiln/launcher/gameart.md,
// `icons/<debug name>_icon.webp`, a mod's item through `modded/items.json`); Kilnwarden gives Kiln's asset API
// (https://assets.kiln.nexus, services/asset-api, which answers the same layout) where its owner allows it.
// Creatures: the game ships no picture per creature. A host may give portraits (AdminHost.creatureIconsRoot, the asset
// API's layout `<template name>@64.webp`); without one, or for a creature without a portrait, the picker draws a glyph of
// the creature's type (beast, humanoid, undead, boss: our own drawings) or the neutral tile.
// Wherever a picture is missing (no host root, an entry without art, art not made yet) the glyph or the neutral tile
// shows instead; nothing is fetched from anywhere the host did not name.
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

/** A root on another web origin (an asset API): it serves the game's own art only, so it has no mod overlay. A root
 *  on a `*.localhost` name is the app's own (the Kiln Launcher on Windows and Android: Tauri's convertFileSrc gives
 *  `http(s)://kiln-asset.localhost/` while the page is `http(s)://tauri.localhost`) and keeps its mods' overlay. */
export function isRemoteRoot(root: string, here: string | null = typeof location === "undefined" ? null : location.origin): boolean {
  if (!/^https?:\/\//i.test(root)) return false;
  try {
    const u = new URL(root);
    if (u.hostname === "localhost" || u.hostname.endsWith(".localhost")) return false;
    return u.origin !== here;
  } catch {
    return false;
  }
}

function overlayOf(root: string): Promise<Record<string, string>> {
  let p = overlays.get(root);
  if (!p && isRemoteRoot(root)) {
    p = Promise.resolve({});
    overlays.set(root, p);
  }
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

// ------------------------------------------------------------------------------------------------------ creatures

/** The creature portraits' base URL (ending in "/"), or null where this host has none. */
export function creatureIconsRoot(): string | null {
  const root = adminHost().creatureIconsRoot?.();
  if (!root) return null;
  return root.endsWith("/") ? root : `${root}/`;
}

/** A creature's 64 px portrait under `root` by its template name; null for a name that cannot be a file name. */
export function creatureIconUrl(root: string, name: string): string | null {
  if (!/^[A-Za-z0-9_][A-Za-z0-9_.-]{0,159}$/.test(name) || name.includes("..")) return null;
  return `${root}${name}@64.webp`;
}

/** The glyph a creature without a portrait gets. */
export type CreatureGlyphType = "beast" | "humanoid" | "undead" | "boss";

/** What creature_catalog says of one creature, as much as the glyph needs. */
export interface CreatureLook {
  name?: string;
  kind?: string;
  faction?: string;
  boss?: boolean;
}

// creature_catalog's factions (Kiln.Creatures Faction) by type; Environment, HitAll, HitOthers, Ancients (constructs)
// and anything newer have no glyph of their own (the neutral tile)
const UNDEAD = new Set(["skeleton", "fogger"]);
const BEAST = new Set(["wildlife", "wildbeast", "farmanimal", "vukah"]);
const HUMANOID = new Set(["scavenger", "cyclops", "drak", "player", "automatedplayer", "playerally"]);

/** A creature's glyph: a boss first, then its faction, then its kind (wildlife and animals: beast; villagers:
 *  humanoid); null where none fits. */
export function creatureGlyph(c: CreatureLook | null | undefined): CreatureGlyphType | null {
  if (!c) return null;
  if (c.boss) return "boss";
  const f = (c.faction ?? "").toLowerCase();
  if (UNDEAD.has(f)) return "undead";
  if (BEAST.has(f)) return "beast";
  if (HUMANOID.has(f)) return "humanoid";
  const k = (c.kind ?? "").toLowerCase();
  if (k === "wildlife" || k === "animal") return "beast";
  if (k === "villager") return "humanoid";
  return null;
}

// our own drawings on the 64 x 64 tile (simple shapes in the tile's colours, no game art)
const GLYPHS: Record<CreatureGlyphType, string[]> = {
  // a paw: pad and four toes
  beast: ["M32 50c-9 0-15-5-15-11 0-5 6-9 15-9s15 4 15 9c0 6-6 11-15 11z", "M17 31a5 6 0 1 0 0.1 0z", "M26 24a5 6 0 1 0 0.1 0z", "M38 24a5 6 0 1 0 0.1 0z", "M47 31a5 6 0 1 0 0.1 0z"],
  // a head and shoulders
  humanoid: ["M32 34a9 9 0 1 0 0.1 0z", "M15 52c1-9 8-14 17-14s16 5 17 14z"],
  // a skull: cranium with two eyes and a jaw
  undead: ["M32 13c-10 0-17 7-17 16 0 6 3 10 7 12v6h20v-6c4-2 7-6 7-12 0-9-7-16-17-16zm-7 13a4 4 0 1 1-0.1 0zm14 0a4 4 0 1 1-0.1 0z", "M25 49h4v4h-4zm6 0h4v4h-4zm6 0h4v4h-4z"],
  // a crown
  boss: ["M14 44l3-22 9 9 6-13 6 13 9-9 3 22z", "M14 47h36v5H14z"],
};

/** A creature type's glyph on the neutral tile. */
export function CreatureGlyph({ type, size = 28 }: { type: CreatureGlyphType; size?: number }) {
  return (
    <svg className={`ka-icon ka-icon-none ka-glyph ka-glyph-${type}`} width={size} height={size} viewBox="0 0 64 64" aria-hidden focusable="false" data-glyph={type}>
      <rect x="4" y="4" width="56" height="56" rx="8" />
      {GLYPHS[type].map((d, i) => <path key={i} d={d} fillRule="evenodd" />)}
    </svg>
  );
}

/** A creature's portrait by its template name; its type's glyph (or the neutral tile) where there is none. */
export function CreatureIcon({ creature, size = 28 }: { creature?: CreatureLook | null; size?: number }) {
  const root = creatureIconsRoot();
  const [broken, setBroken] = useState<string | null>(null);
  const h = root ? health.get(root) : undefined;
  const down = !!h && h.ok === 0 && h.bad >= GIVE_UP;
  const src = root && creature?.name && !down ? creatureIconUrl(root, creature.name) : null;
  if (!src || broken === src) {
    const g = creatureGlyph(creature);
    return g ? <CreatureGlyph type={g} size={size} /> : <IconTile size={size} />;
  }
  const mark = (ok: boolean) => { const x = health.get(root!) ?? { ok: 0, bad: 0 }; health.set(root!, ok ? { ...x, ok: x.ok + 1 } : { ...x, bad: x.bad + 1 }); };
  return <img className="ka-icon" src={src} alt="" width={size} height={size} loading="lazy" draggable={false} onLoad={() => mark(true)} onError={() => { mark(false); setBroken(src); }} />;
}
