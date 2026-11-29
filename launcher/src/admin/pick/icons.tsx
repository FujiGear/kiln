// One source for the pictures the admin pickers show: a tile per entry (admin.css .ka-tile: a slightly lighter square
// with a thin edge, tinted by the item's rarity), holding the entry's picture or, where there is none, a glyph for what
// kind of thing it is.
//   - Items: the game ships an icon per item. The host says where they are (AdminHost.itemIconsRoot): the Kiln Launcher
//     gives its own game art, made from the user's installed game (`icons/<debug name>_icon.webp`, a mod's item through
//     `modded/items.json`: docs/kiln/launcher/gameart.md); Kilnwarden gives Kiln's asset API (https://assets.kiln.nexus,
//     services/asset-api, which answers the same layout) where its owner allows it. Wherever an icon is missing (no
//     host root, an item without art, art not made yet) the tile shows the item category's glyph.
//   - Creatures: the game ships no picture per creature. A host may give portraits (AdminHost.creatureIconsRoot, the
//     asset API's layout `<template name>@64.webp`); without one, or for a creature without a portrait, the tile shows
//     its kind's glyph, or where its kind has none the glyph of its type (beast, humanoid, undead, boss: our own
//     drawings), else the plain creature glyph.
//   - Registry entries, permission nodes: their kind's glyph.
// The glyphs are our own (the launcher's icon set, lucide-react line icons, and the creature type drawings; no game
// art), so a tile without game art is safe to show anywhere (the golden screenshots hold only these). Nothing is
// fetched from anywhere the host did not name.
import {
  Anvil, Archive, Box, Castle, Coins, Dices, Fish, FlaskConical, Gem, Ghost, GitBranch, Hammer, KeyRound, ListOrdered, Music, Package, Palette, PawPrint, Pickaxe,
  Rabbit, ScrollText, Shield, Shirt, Skull, Sparkles, Star, Sword, Swords, Target, User, Wheat, type LucideIcon,
} from "lucide-react";
import { useEffect, useState, type ReactNode } from "react";
import { adminHost } from "../../api/admin";
import { cx } from "../ui";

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

// ---------------------------------------------------------------- glyphs

/** What a tile without a picture draws: an item category (item_search's `category`), a registry or game data kind, a
 *  creature kind, or a few of the pages' own. */
const GLYPHS: Readonly<Record<string, LucideIcon>> = {
  // item categories
  Customization: Shirt, Equipment: Shield, Weapons: Sword, Tools: Pickaxe, Instrument: Music, FishingRod: Fish, BuildTools: Hammer, Consumables: FlaskConical,
  Ammunition: Target, Materials: Box, Blueprints: ScrollText, Currency: Coins, Collectibles: Gem, AnimalFood: Wheat, WeaponGem: Gem, ColorPalette: Palette,
  // registries and game data sections
  items: Package, recipes: Anvil, loot: Archive, drops: Dices, templates: PawPrint, arsenals: Swords, sequences: ListOrdered, buffs: Sparkles, perks: Star,
  skills: GitBranch,
  // creature kinds
  enemy: Skull, wildlife: PawPrint, animal: Rabbit, villager: User, creature: Ghost,
  // the pages' own
  node: KeyRound, item: Package, base: Castle,
};

/** The glyph for a kind of thing; the plain item box for one nothing here knows. */
export const glyphFor = (kind: string | null | undefined): LucideIcon => (kind && GLYPHS[kind]) || Package;

/** A tile's edge: an item's rarity (the game's five), a boss, something a mod added; none: the plain edge. */
export type TileEdge = "common" | "uncommon" | "rare" | "epic" | "legendary" | "boss" | "mod";
const EDGES: readonly string[] = ["common", "uncommon", "rare", "epic", "legendary", "boss", "mod"];

/** A rarity ("Rare") or one of the other edges as the tile's class; undefined for one the game added since. */
export const tileEdge = (rarity: string | null | undefined): TileEdge | undefined => {
  const e = (rarity ?? "").toLowerCase();
  return EDGES.includes(e) ? (e as TileEdge) : undefined;
};

/** The tile: a square with its edge, around a picture (`children`) or, without one, the glyph of `kind`. */
/** `drawing`: drawn instead of the kind's glyph (still a tile without a picture); `glyph`: a creature's type, as
 *  `data-glyph` (creatureGlyph). */
export function Tile({ size = 38, edge, kind, children, className, drawing, glyph }: { size?: number; edge?: TileEdge; kind?: string | null; children?: ReactNode; className?: string; drawing?: ReactNode; glyph?: string | null }) {
  const Glyph = glyphFor(kind);
  return (
    <span className={cx("ka-tile", edge && `ka-edge-${edge}`, !children && "ka-icon-none", className)} style={{ width: size, height: size }} aria-hidden data-glyph={glyph ?? undefined}>
      {children ?? drawing ?? <Glyph size={Math.round(size * 0.52)} strokeWidth={1.6} focusable={false} />}
    </span>
  );
}

/** The neutral tile: what an entry without a picture shows. */
export function IconTile({ size = 38, kind, edge }: { size?: number; kind?: string | null; edge?: TileEdge }) {
  return <Tile size={size} kind={kind} edge={edge} />;
}

/** An item's icon by its debug name, on its tile (the edge in its rarity's colour); the category's glyph where there
 *  is no icon. */
export function ItemIcon({ name, size = 38, rarity, category }: { name?: string | null; size?: number; rarity?: string | null; category?: string | null }) {
  const root = itemIconsRoot();
  const [overlay, setOverlay] = useState<Record<string, string> | null>(null);
  const [broken, setBroken] = useState<string | null>(null);
  const [shown, setShown] = useState<string | null>(null);
  useEffect(() => {
    if (!root) return;
    let live = true;
    void overlayOf(root).then((m) => { if (live) setOverlay(m); });
    return () => { live = false; };
  }, [root]);
  const h = root ? health.get(root) : undefined;
  const down = !!h && h.ok === 0 && h.bad >= GIVE_UP;
  const src = root && name && overlay && !down ? itemIconUrl(root, name, overlay) : null;
  const edge = tileEdge(rarity);
  const kind = category && GLYPHS[category] ? category : "item";
  if (!src || broken === src) return <Tile size={size} edge={edge} kind={kind} />;
  const mark = (ok: boolean) => { const x = health.get(root!) ?? { ok: 0, bad: 0 }; health.set(root!, ok ? { ...x, ok: x.ok + 1 } : { ...x, bad: x.bad + 1 }); };
  // the picture is drawn a little inside the tile, at whole pixels (a 256 px icon scaled down stays sharp)
  const px = Math.max(16, Math.round(size * 0.84 / 2) * 2);
  return (
    <Tile size={size} edge={edge} kind={kind}>
      <img className={cx("ka-icon", shown === src && "on")} src={src} alt="" width={px} height={px} loading="lazy" decoding="async" draggable={false}
        onLoad={() => { mark(true); setShown(src); }} onError={() => { mark(false); setBroken(src); }} />
    </Tile>
  );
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

// our own drawings on the 64 x 64 square (simple shapes in the tile's colour, no game art; inside a .ka-tile only the
// shapes are drawn, admin.css)
const TYPE_GLYPHS: Record<CreatureGlyphType, string[]> = {
  // a paw: pad and four toes
  beast: ["M32 50c-9 0-15-5-15-11 0-5 6-9 15-9s15 4 15 9c0 6-6 11-15 11z", "M17 31a5 6 0 1 0 0.1 0z", "M26 24a5 6 0 1 0 0.1 0z", "M38 24a5 6 0 1 0 0.1 0z", "M47 31a5 6 0 1 0 0.1 0z"],
  // a head and shoulders
  humanoid: ["M32 34a9 9 0 1 0 0.1 0z", "M15 52c1-9 8-14 17-14s16 5 17 14z"],
  // a skull: cranium with two eyes and a jaw
  undead: ["M32 13c-10 0-17 7-17 16 0 6 3 10 7 12v6h20v-6c4-2 7-6 7-12 0-9-7-16-17-16zm-7 13a4 4 0 1 1-0.1 0zm14 0a4 4 0 1 1-0.1 0z", "M25 49h4v4h-4zm6 0h4v4h-4zm6 0h4v4h-4z"],
  // a crown
  boss: ["M14 44l3-22 9 9 6-13 6 13 9-9 3 22z", "M14 47h36v5H14z"],
};

/** A creature type's drawing (in a tile: CreatureIcon, where the creature's kind has no glyph of its own). */
export function CreatureGlyph({ type, size = 28 }: { type: CreatureGlyphType; size?: number }) {
  return (
    <svg className={`ka-glyph ka-glyph-${type}`} width={size} height={size} viewBox="0 0 64 64" aria-hidden focusable="false" data-glyph={type}>
      <rect x="4" y="4" width="56" height="56" rx="8" />
      {TYPE_GLYPHS[type].map((d, i) => <path key={i} d={d} fillRule="evenodd" />)}
    </svg>
  );
}

/** A creature's tile: its portrait by its template name where the host has one (AdminHost.creatureIconsRoot), else its
 *  kind's glyph (enemy, wildlife, animal, villager), else its type's drawing (creatureGlyph), else the plain creature
 *  glyph; a boss with the boss edge, a creature a mod added with the mod edge. `creature` (a catalog row) or the
 *  separate fields; the separate ones count where the row says nothing. */
export function CreatureIcon({ creature, kind, boss, modded, size = 38 }: { creature?: CreatureLook | null; kind?: string | null; boss?: boolean; modded?: boolean; size?: number }) {
  const look: CreatureLook = { ...creature, kind: creature?.kind ?? kind ?? undefined, boss: creature?.boss ?? boss };
  const root = creatureIconsRoot();
  const [broken, setBroken] = useState<string | null>(null);
  const [shown, setShown] = useState<string | null>(null);
  const h = root ? health.get(root) : undefined;
  const down = !!h && h.ok === 0 && h.bad >= GIVE_UP;
  const src = root && look.name && !down ? creatureIconUrl(root, look.name) : null;
  const type = creatureGlyph(look);
  const edge: TileEdge | undefined = look.boss ? "boss" : modded ? "mod" : undefined;
  const own = look.kind && GLYPHS[look.kind] ? look.kind : null;
  if (!src || broken === src) {
    const drawing = !own && type ? <CreatureGlyph type={type} size={Math.round(size * 0.62)} /> : undefined;
    return <Tile size={size} edge={edge} kind={own ?? "creature"} drawing={drawing} glyph={type} />;
  }
  const mark = (ok: boolean) => { const x = health.get(root!) ?? { ok: 0, bad: 0 }; health.set(root!, ok ? { ...x, ok: x.ok + 1 } : { ...x, bad: x.bad + 1 }); };
  // the portrait is drawn a little inside the tile, at whole pixels, as an item's icon
  const px = Math.max(16, Math.round(size * 0.84 / 2) * 2);
  return (
    <Tile size={size} edge={edge} kind={own ?? "creature"} glyph={type}>
      <img className={cx("ka-icon", shown === src && "on")} src={src} alt="" width={px} height={px} loading="lazy" decoding="async" draggable={false}
        onLoad={() => { mark(true); setShown(src); }} onError={() => { mark(false); setBroken(src); }} />
    </Tile>
  );
}
