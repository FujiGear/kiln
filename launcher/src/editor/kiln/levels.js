// Save item levels, rarity and applied upgrades are bytes (shared/character.mjs). The saved level includes upgrades.
//
// The game's rule (docs/re/items.md, "Levels the game keeps"): every gear item the game makes from a save (a character
// joining, a world loading) is re-levelled once by rebalance_perks_and_level: level = upgrades + clamp(level - upgrades,
// minLevel, maxLevel) of its type. A crafted piece, an eternal spell and most other gear have ONE level (minLevel ==
// maxLevel), so any other level is reset at once; loot gear has a range (1..55, 30..55, gems 1..105). data/items.json
// holds each vanilla item's range, the same as the game's own for build 26430625 (all 4,261 items both have).
// A mod's item and an item without a level range: the editor cannot know the rule, only the save's byte bounds them.
import items from '../data/items.json';

export const MAX_ITEM_LEVEL = 255;
const byte = (v) => Math.max(0, Math.min(MAX_ITEM_LEVEL, Math.floor(Number(v)) || 0));

// Use the instance's own upgrade capacity, not the catalog's rarity or a fixed five-upgrade assumption.
export const upgradeLimit = (entry) => byte(entry.maxUpgrades ?? MAX_ITEM_LEVEL);
const applied = (entry) => Math.min(upgradeLimit(entry), byte(entry.upgrades ?? 0));

/** The item type's level range when the editor knows the game's rule for it (a vanilla item with a level), else null. */
export function levelRange(itemId) {
  const it = items[itemId];
  if (!it || it.modded) return null;
  const { minLevel: min, maxLevel: max } = it;
  if (!Number.isInteger(min) || !Number.isInteger(max) || min < 1 || max < min) return null;
  return { min, max };
}

/** The levels the game keeps for this entry: its type's range plus the upgrades the save holds. null: not known. */
export function keptRange(entry) {
  const r = entry?.level !== undefined ? levelRange(entry.itemId) : null;
  if (!r) return null;
  const upgrades = byte(entry.upgrades ?? 0);
  return { ...r, upgrades, lo: Math.min(MAX_ITEM_LEVEL, r.min + upgrades), hi: Math.min(MAX_ITEM_LEVEL, r.max + upgrades) };
}

/** The level the game gives this entry when it makes the item (rebalance_perks_and_level's arithmetic, unsigned like
 *  the game's: a level below the upgrades counts as far above the range), or null when the rule is not known. */
export function keptLevel(entry) {
  const k = keptRange(entry);
  if (!k) return null;
  const base = entry.level - k.upgrades;
  return Math.min(MAX_ITEM_LEVEL, k.upgrades + (base < 0 ? k.max : Math.max(k.min, Math.min(k.max, base))));
}

/** Only called for an edit, never while reading or displaying a save: a level the game keeps, within the byte. */
export function clampItemLevel(entry, value) {
  const v = Math.max(applied(entry), byte(value));
  const k = keptRange(entry);
  return k ? Math.max(k.lo, Math.min(k.hi, v)) : v;
}

/** Changing upgrades changes the total level too; rarity is changed only when the player chose a rarity. */
export function setItemUpgrades(entry, value, rarity) {
  const next = { ...entry };
  if (rarity !== undefined) next.maxUpgrades = byte(rarity);
  next.upgrades = Math.min(upgradeLimit(next), byte(value));
  if (entry.level !== undefined) {
    const base = Math.max(0, entry.level - (entry.upgrades ?? 0));
    next.level = clampItemLevel(next, base + next.upgrades);
  }
  return next;
}

/** A template creates a new item; unlike an existing save's entry, its values are bounded now. */
export function newItemLevels(entry) {
  const next = entry.maxUpgrades !== undefined || entry.upgrades !== undefined
    ? setItemUpgrades(entry, entry.upgrades ?? 0, entry.maxUpgrades) : { ...entry };
  if (next.level !== undefined) next.level = clampItemLevel(next, next.level);
  return next;
}

/** The entries (worn, inventory, backpack) whose saved level the game resets when it makes them, with the level it
 *  keeps. Loaded values are never changed by the editor; Save says which ones the game will change. */
export function levelResets(model) {
  const out = [];
  for (const list of [model?.equipment, model?.main, model?.extra]) {
    for (const entry of list ?? []) {
      const kept = keptLevel(entry);
      if (kept !== null && kept !== entry.level) out.push({ entry, kept });
    }
  }
  return out;
}

/** Write validation is deliberately byte-only: never reject a game-written value for exceeding catalog limits. */
export const itemLevelsFit = (entry) => ['level', 'maxUpgrades', 'upgrades'].every((key) =>
  entry[key] === undefined || (Number.isInteger(entry[key]) && entry[key] >= 0 && entry[key] <= MAX_ITEM_LEVEL));
