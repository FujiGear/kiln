// The item picker: the server's items (Kiln.Admin's item_search: the game's and the mods') as a searchable list with
// each item's icon, name, category, level range and rarity (its colour and the word), wherever a page wants an item:
// "Give item", a kept item edit, a recipe's ingredient. Stored as the item's number (ItemPicker, what give_item and
// spawn_item take) or as its debug name (ItemNamePicker, what the registries and item_edits_set take).
// A server whose item_search has no category and rarity yet (Kiln.Admin before 0.2.0-dev.31.34) lists names with
// "gear" or "stacks", as before; without item_search at all it is the id box with a hint.
import { useMemo, useState } from "react";
import { useAdminQuery, useHasOp } from "../../api/admin";
import { t as tr, useT } from "../../i18n";
import { itemNames, rarityLabel, useModItemNames } from "../common";
import type { ItemHit } from "../types";
import { pretty, useDebounced } from "../ui";
import { Choice } from "./controls";
import { EntityPicker } from "./EntityPicker";
import { ItemIcon } from "./icons";
import type { PickOption, PickTag } from "./logic";

const RARITIES = ["Common", "Uncommon", "Rare", "Epic", "Legendary"];
const CATEGORIES = ["Customization", "Equipment", "Weapons", "Tools", "Instrument", "FishingRod", "BuildTools", "Consumables", "Ammunition", "Materials", "Blueprints", "Currency", "Collectibles", "AnimalFood", "WeaponGem", "ColorPalette"];

/** A rarity's class (its colour; admin.css .ka-rarity-*), or undefined for one the game added since. */
export const rarityTone = (rarity: string | null | undefined): string | undefined =>
  rarity && RARITIES.includes(rarity) ? `ka-rarity-${rarity.toLowerCase()}` : undefined;

/** A rarity in the current language (others as they are). */
export const rarityWord = rarityLabel;

/** The rarity to give gear at: the item's own (`own`: that choice's words), or one of the game's five, each in its
 *  colour. "" is the item's own. */
export function RarityChoice({ value, onChange, own, id }: { value: string; onChange: (rarity: string) => void; own: string; id?: string }) {
  const t = useT();
  return (
    <Choice id={id} aria-label={t("admin.players.rarity")} value={value} onChange={onChange} segmentedMax={6}
      options={[{ value: "", label: own }, ...RARITIES.map((r) => ({ value: r, label: <span className={rarityTone(r)}>{rarityWord(r)}</span> }))]} />
  );
}

/** An item category in the current language (one the game added since: its name spaced out). */
export function categoryLabel(category: string): string {
  return CATEGORIES.includes(category) ? tr(`admin.pick.item.category.${category}`) : pretty(category);
}

/** An item_search hit's facts: its category (else gear or stacks), its level range, its rarity, a blueprint. */
export function itemTags(i: ItemHit): PickTag[] {
  const tags: PickTag[] = [];
  tags.push({ label: i.category && !/^\d+$/.test(i.category) ? categoryLabel(i.category) : i.gear ? tr("admin.items.gear") : tr("admin.items.stacks") });
  if (i.gear && i.levelMin) tags.push({ label: i.levelMax && i.levelMax !== i.levelMin ? tr("admin.pick.creature.levels", { min: i.levelMin, max: i.levelMax }) : tr("admin.pick.creature.level", { level: i.levelMin }) });
  if (!i.gear && i.maxStack && i.maxStack > 1) tags.push({ label: tr("admin.pick.item.stack", { n: i.maxStack }) });
  if (i.rarity && !/^\d+$/.test(i.rarity) && (i.gear || i.rarity !== "Common")) tags.push({ label: rarityWord(i.rarity), tone: i.rarity === "Common" ? "idle" : i.rarity === "Legendary" ? "gold" : "info" });
  if (i.blueprint) tags.push({ label: tr("admin.pick.item.blueprint") });
  return tags;
}

/** The hits as the picker lists them, in the server's order. `by`: stored as the item's number or as its debug name. */
export function itemOptions(hits: readonly ItemHit[], mod: ReadonlyMap<string, string> = new Map(), by: "id" | "name" = "id"): PickOption<ItemHit>[] {
  const out: PickOption<ItemHit>[] = [];
  for (const i of hits) {
    const n = itemNames(i, mod);
    const debug = i.debug ?? n.debug ?? null;
    if (by === "name" && !debug) continue;
    out.push({
      id: by === "name" ? debug! : String(i.id), name: n.name, sub: debug && debug !== n.name ? `${debug} · #${i.id}` : `#${i.id}`,
      tags: itemTags(i), tone: rarityTone(i.rarity), icon: debug, keywords: debug ?? "", data: { ...i, name: n.name },
    });
  }
  return out;
}

/** An item id as somebody types it: "#471823515" or "471823515" is the number; anything else is not one. */
export const rawItemId = (text: string): string | null => /^#?(\d{3,})$/.exec(text.trim())?.[1] ?? null;

const icon = (o: PickOption<ItemHit>) => <ItemIcon name={o.icon} size={26} />;

function useItemSearch(text: string) {
  const q = useDebounced(text.trim(), 180);
  const has = useHasOp("item_search");
  const search = useAdminQuery<ItemHit[]>("item_search", { q }, { enabled: has && q.length >= 2, staleTime: 60_000 });
  return { has, hits: q.length >= 2 ? search.data : undefined, loading: search.isFetching || q !== text.trim() };
}

/** An item by its number (give_item, spawn_item). */
export function ItemPicker({ value, onPick, placeholder, id, "aria-label": aria }: { value: ItemHit | null; onPick: (i: ItemHit | null) => void; placeholder?: string; id?: string; "aria-label"?: string }) {
  const t = useT();
  const [text, setText] = useState("");
  const { has, hits, loading } = useItemSearch(text);
  const mod = useModItemNames();
  const options = useMemo(() => itemOptions(hits ?? [], mod), [hits, mod, t]); // eslint-disable-line react-hooks/exhaustive-deps
  const selected = useMemo(() => (value ? itemOptions([value], mod)[0] ?? null : null), [value, mod, t]); // eslint-disable-line react-hooks/exhaustive-deps
  return (
    <EntityPicker<ItemHit>
      id={id}
      aria-label={aria}
      value={value ? String(value.id) : ""}
      selected={selected}
      options={options}
      ranked
      minChars={2}
      loading={loading}
      onQuery={setText}
      onChange={(v, o) => onPick(o?.data ?? (rawItemId(v) ? { id: Number(rawItemId(v)), name: `#${rawItemId(v)}`, gear: false } : null))}
      normalizeRaw={rawItemId}
      renderIcon={icon}
      unavailable={!has}
      unavailableHint={t("admin.common.noItemSearch")}
      placeholder={placeholder ?? t("admin.common.searchItems")}
      rawPlaceholder={t("admin.pick.item.raw")}
    />
  );
}

/** An item by its debug name (item_edits_set, the registries): `value` may carry a Kiln id's `game:` prefix. */
export function ItemNamePicker({ value, onChange, placeholder, id, "aria-label": aria, disabled }: { value: string; onChange: (name: string, item?: ItemHit) => void; placeholder?: string; id?: string; "aria-label"?: string; disabled?: boolean }) {
  const t = useT();
  const [text, setText] = useState("");
  const { has, hits, loading } = useItemSearch(text);
  const mod = useModItemNames();
  const bare = value.replace(/^game:/i, "");
  // the stored item's own row (its name, its icon): one search for it
  const own = useAdminQuery<ItemHit[]>("item_search", { q: bare }, { enabled: has && bare.length >= 2 && !bare.includes(":"), staleTime: 60_000 });
  const options = useMemo(() => itemOptions(hits ?? [], mod, "name"), [hits, mod, t]); // eslint-disable-line react-hooks/exhaustive-deps
  const selected = useMemo(() => itemOptions(own.data ?? [], mod, "name").find((o) => o.id.toLowerCase() === bare.toLowerCase()) ?? null, [own.data, mod, bare, t]); // eslint-disable-line react-hooks/exhaustive-deps
  return (
    <EntityPicker<ItemHit>
      id={id}
      aria-label={aria}
      disabled={disabled}
      value={value}
      selected={selected}
      options={options}
      ranked
      minChars={2}
      loading={loading}
      onQuery={setText}
      onChange={(v, o) => onChange(v, o?.data)}
      renderIcon={icon}
      unavailable={!has}
      unavailableHint={t("admin.common.noItemSearch")}
      placeholder={placeholder ?? t("admin.common.searchItems")}
      rawPlaceholder={t("admin.pick.item.rawName")}
    />
  );
}
