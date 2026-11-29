// One source for the pictures the admin pickers show: a tile per entry (admin.css .ka-tile: a slightly lighter square
// with a thin edge, tinted by the item's rarity), holding the entry's picture or, where there is none, a glyph for what
// kind of thing it is.
//   - Items: the game ships an icon per item. The host says where they are (AdminHost.itemIconsRoot: the Kiln Launcher
//     gives its own game art, made from the user's installed game, `icons/<debug name>_icon.webp`, a mod's item through
//     `modded/items.json`: docs/kiln/launcher/gameart.md; a web host without game art gives nothing). Wherever an icon
//     is missing (no host root, an item without art, art not made yet) the tile shows the item category's glyph.
//   - Creatures, registry entries, permission nodes: the game ships no picture per creature, so a creature's tile shows
//     its kind's glyph (a portrait can take its place when a host has one).
// The glyphs are the launcher's own icon set (lucide-react: line icons, no game art), so a tile without game art is
// safe to show anywhere (the golden screenshots hold only these). Nothing is ever fetched from anywhere else.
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
export function Tile({ size = 38, edge, kind, children, className }: { size?: number; edge?: TileEdge; kind?: string | null; children?: ReactNode; className?: string }) {
  const Glyph = glyphFor(kind);
  return (
    <span className={cx("ka-tile", edge && `ka-edge-${edge}`, !children && "ka-icon-none", className)} style={{ width: size, height: size }} aria-hidden>
      {children ?? <Glyph size={Math.round(size * 0.52)} strokeWidth={1.6} focusable={false} />}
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

/** A creature's tile: its kind's glyph (enemy, wildlife, animal, villager), a boss with the boss edge, a creature a mod
 *  added with the mod edge. */
export function CreatureIcon({ kind, boss, modded, size = 38 }: { kind?: string | null; boss?: boolean; modded?: boolean; size?: number }) {
  return <Tile size={size} kind={kind && GLYPHS[kind] ? kind : "creature"} edge={boss ? "boss" : modded ? "mod" : undefined} />;
}
