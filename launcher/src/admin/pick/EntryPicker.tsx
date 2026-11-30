// The entry picker: an entry of the content registries (items, recipes, loot, drop tables: content_search) or of the
// game data (templates, arsenals, sequences, buffs, perks, skills, item data: gamedata_search), found by name and
// listed in groups by kind, instead of typing a name or an id. Every kind is searched at once (`only` narrows it to
// one); a name or a 0x id typed as it is still opens that entry (the picker's raw id).
// A row leads with the name players see (./names.tsx entryLabel: an item's name, a recipe's result's, a creature
// template's; a marked guess where nobody has one), on a tile with the item's icon (a recipe shows what it makes) or
// the kind's glyph; the debug name and the id are only the row's hover title and description.
import { useMemo, useState } from "react";
import { useAdminQuery, useHasOp } from "../../api/admin";
import { t as tr, useT } from "../../i18n";
import { useModItemNames } from "../common";
import { useDebounced } from "../ui";
import { useCreatureRows } from "./CreaturePicker";
import { EntityPicker } from "./EntityPicker";
import { ItemIcon, Tile, tileEdge } from "./icons";
import { categoryLabel, rarityTone, rarityWord } from "./ItemPicker";
import type { PickOption, PickTag } from "./logic";
import { entryLabel, useGameNames, type NameSources } from "./names";

/** A search hit: content_search's `{id, name, modified}` with its kind, or gamedata_search's row (kind = section).
 *  Since 0.2.0-dev.31.35 content_search also says what the entry is to a player (Ops.Content.cs AddContentSubject). */
export interface EntryHit {
  kind: string;
  id: string;
  /** the entry's debug name */
  name: string;
  modified?: boolean;
  /** game data: an entry a mod added */
  clone?: boolean;
  guid?: string | null;
  /** the name players see: an item's, a recipe's first result's, a creature template's (the picker fills that one) */
  display?: string | null;
  /** the number of the item it stands for (an item or its loot data: itself; a recipe: its first result) */
  item?: number | null;
  /** that item's debug name: its icon's key */
  icon?: string | null;
  rarity?: string | null;
  category?: string | null;
  gear?: boolean;
}

/** A gamedata_search row. Older servers omit the display name. */
export interface GameDataRow extends Omit<EntryHit, "kind"> {
  section: string;
  displayName?: string;
  displayNameDerived?: boolean;
}

export function gameDataHit(row: GameDataRow, templateName?: string): EntryHit {
  const display = templateName || row.display || (row.displayNameDerived ? undefined : row.displayName);
  return { ...row, kind: row.section, display };
}

export interface EntryRef {
  kind: string;
  name: string;
  /** the hit it was picked as (its display name, its icon), where it came from the list */
  hit?: EntryHit;
}

export const CONTENT_KINDS = ["items", "recipes", "loot", "drops"] as const;
export const GAMEDATA_SECTIONS = ["templates", "arsenals", "sequences", "buffs", "perks", "skills", "items"] as const;

/** What an entry is stored as in the picker: its kind and its name. */
export const entryKey = (kind: string, name: string) => `${kind}/${name}`;

/** A picker id back to its entry; a raw name or id without a kind goes to `fallback` (the kind the page is on). */
export function parseEntryKey(key: string, fallback: string, kinds: readonly string[] = [...CONTENT_KINDS, ...GAMEDATA_SECTIONS]): EntryRef | null {
  const s = key.trim();
  if (!s) return null;
  const i = s.indexOf("/");
  if (i > 0 && kinds.includes(s.slice(0, i)) && s.length > i + 1) return { kind: s.slice(0, i), name: s.slice(i + 1) };
  return { kind: fallback, name: s };
}

/** The debug name of the item whose icon an entry shows: its own for an item (or what the server says), a recipe's
 *  first result's; none for the other kinds. */
export const entryIcon = (h: Pick<EntryHit, "kind" | "name" | "icon">): string | null => h.icon ?? (h.kind === "items" ? h.name : null);

/** One hit as the picker lists it: the name players see and its facts; its debug name and id only its hover title and
 *  description (EntityPicker: never drawn as text). */
export function entryOption(h: EntryHit, label: (kind: string) => string, src: NameSources = {}): PickOption<EntryHit> {
  const shown = entryLabel(h, src);
  const tags: PickTag[] = [];
  if (h.category && !/^\d+$/.test(h.category)) tags.push({ label: categoryLabel(h.category) });
  if (h.rarity && !/^\d+$/.test(h.rarity) && (h.gear || h.rarity !== "Common")) tags.push({ label: rarityWord(h.rarity), tone: h.rarity === "Common" ? "idle" : h.rarity === "Legendary" ? "gold" : "info" });
  if (h.modified) tags.push({ label: tr("admin.gameData.changed"), tone: "ember" });
  if (h.clone) tags.push({ label: tr("admin.gameData.clone"), tone: "info" });
  return {
    id: entryKey(h.kind, h.name), name: shown.name, guess: shown.guess, ref: h.id ? `${h.name} · ${h.id}` : h.name, tags, group: label(h.kind), tone: rarityTone(h.rarity),
    icon: entryIcon(h), keywords: `${h.guid ?? ""} ${h.display ?? ""}`, aliases: h.id ? [h.name, h.id] : [h.name], data: h,
  };
}

/** The hits as the picker lists them, in the order they came (the server's, kind by kind). */
export function entryOptions(hits: readonly EntryHit[], label: (kind: string) => string, src: NameSources = {}): PickOption<EntryHit>[] {
  return hits.map((h) => entryOption(h, label, src));
}

/** An entry's tile: the item's icon (its own, or the one a recipe makes), else the glyph of its kind. */
export function EntryIcon({ hit, size = 38 }: { hit: Pick<EntryHit, "kind" | "name" | "icon" | "rarity" | "category">; size?: number }) {
  const name = entryIcon(hit);
  if (name) return <ItemIcon name={name} size={size} rarity={hit.rarity} category={hit.category ?? (hit.kind === "recipes" ? "recipes" : null)} />;
  return <Tile size={size} kind={hit.kind} edge={tileEdge(hit.rarity)} />;
}

const icon = (o: PickOption<EntryHit>) => (o.data ? <EntryIcon hit={o.data} /> : null);

interface Props {
  value: EntryRef | null;
  onChange: (entry: EntryRef | null, hit?: EntryHit) => void;
  /** search this kind only (the page's filter); none: every kind */
  only?: string | null;
  label: (kind: string) => string;
  placeholder?: string;
  id?: string;
  "aria-label"?: string;
}

function View({ kinds, hits, has, loading, minChars, onText, value, onChange, only, label, ...rest }: Props & { kinds: readonly string[]; hits: EntryHit[]; has: boolean; loading: boolean; minChars: number; onText: (s: string) => void }) {
  const t = useT();
  const game = useGameNames();
  const mod = useModItemNames();
  const options = useMemo(() => entryOptions(hits, label, { game, mod }), [hits, label, game, mod, t]); // eslint-disable-line react-hooks/exhaustive-deps
  // the stored entry: as it was picked; an entry opened by a typed name or id is only known by that
  const selected = useMemo<PickOption<EntryHit> | null>(
    () => (value ? entryOption(value.hit ?? { kind: value.kind, id: "", name: value.name }, label, { game, mod }) : null),
    [value, label, game, mod, t], // eslint-disable-line react-hooks/exhaustive-deps
  );
  const fallback = only ?? value?.kind ?? kinds[0];
  return (
    <EntityPicker<EntryHit>
      {...rest}
      value={value ? entryKey(value.kind, value.name) : ""}
      selected={selected}
      options={options}
      ranked
      minChars={minChars}
      loading={loading}
      onQuery={onText}
      onChange={(key, o) => onChange(o?.data ? { kind: o.data.kind, name: o.data.name, hit: o.data } : parseEntryKey(key, fallback, kinds), o?.data)}
      renderIcon={icon}
      unavailable={!has}
      rawPlaceholder={t("admin.pick.entry.raw")}
    />
  );
}

/** An entry of the content registries. */
export function ContentEntryPicker(p: Props) {
  const [text, setText] = useState("");
  const q = useDebounced(text.trim(), 200);
  const has = useHasOp("content_search");
  const on = (k: string) => has && q.length >= 2 && (!p.only || p.only === k);
  // one search per registry (always these four, in this order)
  const a = useAdminQuery<Omit<EntryHit, "kind">[]>("content_search", { kind: CONTENT_KINDS[0], q, limit: 12 }, { enabled: on(CONTENT_KINDS[0]), staleTime: 30_000 });
  const b = useAdminQuery<Omit<EntryHit, "kind">[]>("content_search", { kind: CONTENT_KINDS[1], q, limit: 12 }, { enabled: on(CONTENT_KINDS[1]), staleTime: 30_000 });
  const c = useAdminQuery<Omit<EntryHit, "kind">[]>("content_search", { kind: CONTENT_KINDS[2], q, limit: 12 }, { enabled: on(CONTENT_KINDS[2]), staleTime: 30_000 });
  const d = useAdminQuery<Omit<EntryHit, "kind">[]>("content_search", { kind: CONTENT_KINDS[3], q, limit: 12 }, { enabled: on(CONTENT_KINDS[3]), staleTime: 30_000 });
  const all = [a, b, c, d];
  const hits = useMemo(
    () => (q.length >= 2 ? all.flatMap((r, i) => (on(CONTENT_KINDS[i]) ? (r.data ?? []).map((h) => ({ ...h, kind: CONTENT_KINDS[i] as string })) : [])) : []),
    [a.data, b.data, c.data, d.data, q, p.only, has], // eslint-disable-line react-hooks/exhaustive-deps
  );
  return <View {...p} kinds={CONTENT_KINDS} hits={hits} has={has} minChars={2} onText={setText} loading={q !== text.trim() || all.some((r) => r.isFetching)} />;
}

/** An entry of the game data. Its search lists a section's first entries before anything is typed. */
export function GameDataEntryPicker(p: Props) {
  const [text, setText] = useState("");
  const q = useDebounced(text.trim(), 200);
  const has = useHasOp("gamedata_search");
  const S = GAMEDATA_SECTIONS;
  const on = (k: string) => has && (!p.only || p.only === k);
  const limit = p.only ? 60 : 8;
  const r0 = useAdminQuery<GameDataRow[]>("gamedata_search", { section: S[0], q, limit }, { enabled: on(S[0]), staleTime: 30_000 });
  const r1 = useAdminQuery<GameDataRow[]>("gamedata_search", { section: S[1], q, limit }, { enabled: on(S[1]), staleTime: 30_000 });
  const r2 = useAdminQuery<GameDataRow[]>("gamedata_search", { section: S[2], q, limit }, { enabled: on(S[2]), staleTime: 30_000 });
  const r3 = useAdminQuery<GameDataRow[]>("gamedata_search", { section: S[3], q, limit }, { enabled: on(S[3]), staleTime: 30_000 });
  const r4 = useAdminQuery<GameDataRow[]>("gamedata_search", { section: S[4], q, limit }, { enabled: on(S[4]), staleTime: 30_000 });
  const r5 = useAdminQuery<GameDataRow[]>("gamedata_search", { section: S[5], q, limit }, { enabled: on(S[5]), staleTime: 30_000 });
  const r6 = useAdminQuery<GameDataRow[]>("gamedata_search", { section: S[6], q, limit }, { enabled: on(S[6]), staleTime: 30_000 });
  const all = [r0, r1, r2, r3, r4, r5, r6];
  // a template is a creature's: the creature catalog knows what players call it
  const creatures = useCreatureRows();
  const shown = useMemo(() => new Map(creatures.rows.filter((c) => c.display).map((c) => [c.name.toLowerCase(), c.display!])), [creatures.rows]);
  const hits = useMemo(
    () => all.flatMap((r, i) => (on(S[i]) ? (r.data ?? []).map((h) => gameDataHit(h, h.section === "templates" ? shown.get(h.name.toLowerCase()) : undefined)) : [])),
    [r0.data, r1.data, r2.data, r3.data, r4.data, r5.data, r6.data, p.only, has, shown], // eslint-disable-line react-hooks/exhaustive-deps
  );
  return <View {...p} kinds={GAMEDATA_SECTIONS} hits={hits} has={has} minChars={0} onText={setText} loading={q !== text.trim() || all.some((r) => r.isFetching)} />;
}
