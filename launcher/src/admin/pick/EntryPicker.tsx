// The entry picker: an entry of the content registries (items, recipes, loot, drop tables: content_search) or of the
// game data (templates, arsenals, sequences, buffs, perks, skills, item data: gamedata_search), found by name and
// listed in groups by kind, instead of typing a name or an id. Every kind is searched at once (`only` narrows it to
// one); a name or a 0x id typed as it is still opens that entry (the picker's raw id).
import { useMemo, useState } from "react";
import { useAdminQuery, useHasOp } from "../../api/admin";
import { t as tr, useT } from "../../i18n";
import { useDebounced } from "../ui";
import { EntityPicker } from "./EntityPicker";
import { ItemIcon } from "./icons";
import type { PickOption, PickTag } from "./logic";

/** A search hit: content_search's `{id, name, modified}` with its kind, or gamedata_search's row (kind = section). */
export interface EntryHit {
  kind: string;
  id: string;
  name: string;
  modified?: boolean;
  /** game data: an entry a mod added */
  clone?: boolean;
  guid?: string | null;
}

export interface EntryRef {
  kind: string;
  name: string;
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

/** The hits as the picker lists them, in the order they came (the server's, kind by kind). */
export function entryOptions(hits: readonly EntryHit[], label: (kind: string) => string): PickOption<EntryHit>[] {
  return hits.map((h) => {
    const tags: PickTag[] = [];
    if (h.modified) tags.push({ label: tr("admin.gameData.changed"), tone: "ember" });
    if (h.clone) tags.push({ label: tr("admin.gameData.clone"), tone: "info" });
    return { id: entryKey(h.kind, h.name), name: h.name, sub: h.id, tags, group: label(h.kind), icon: h.kind === "items" ? h.name : null, keywords: h.guid ?? "", data: h };
  });
}

const icon = (o: PickOption<EntryHit>) => (o.data?.kind === "items" || o.id.startsWith("items/") ? <ItemIcon name={o.icon} size={24} /> : null);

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
  const options = useMemo(() => entryOptions(hits, label), [hits, label, t]); // eslint-disable-line react-hooks/exhaustive-deps
  const selected = useMemo<PickOption<EntryHit> | null>(
    () => (value ? { id: entryKey(value.kind, value.name), name: value.name, sub: label(value.kind), icon: value.kind === "items" ? value.name : null } : null),
    [value, label],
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
      onChange={(key, o) => onChange(o?.data ? { kind: o.data.kind, name: o.data.name } : parseEntryKey(key, fallback, kinds), o?.data)}
      renderIcon={kinds.includes("items") ? icon : undefined}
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
  type Row = { section: string; name: string; id: string; guid: string | null; modified: boolean; clone: boolean };
  const r0 = useAdminQuery<Row[]>("gamedata_search", { section: S[0], q, limit }, { enabled: on(S[0]), staleTime: 30_000 });
  const r1 = useAdminQuery<Row[]>("gamedata_search", { section: S[1], q, limit }, { enabled: on(S[1]), staleTime: 30_000 });
  const r2 = useAdminQuery<Row[]>("gamedata_search", { section: S[2], q, limit }, { enabled: on(S[2]), staleTime: 30_000 });
  const r3 = useAdminQuery<Row[]>("gamedata_search", { section: S[3], q, limit }, { enabled: on(S[3]), staleTime: 30_000 });
  const r4 = useAdminQuery<Row[]>("gamedata_search", { section: S[4], q, limit }, { enabled: on(S[4]), staleTime: 30_000 });
  const r5 = useAdminQuery<Row[]>("gamedata_search", { section: S[5], q, limit }, { enabled: on(S[5]), staleTime: 30_000 });
  const r6 = useAdminQuery<Row[]>("gamedata_search", { section: S[6], q, limit }, { enabled: on(S[6]), staleTime: 30_000 });
  const all = [r0, r1, r2, r3, r4, r5, r6];
  const hits = useMemo(
    () => all.flatMap((r, i) => (on(S[i]) ? (r.data ?? []).map((h) => ({ kind: S[i] as string, id: h.id, name: h.name, guid: h.guid, modified: h.modified, clone: h.clone })) : [])),
    [r0.data, r1.data, r2.data, r3.data, r4.data, r5.data, r6.data, p.only, has], // eslint-disable-line react-hooks/exhaustive-deps
  );
  return <View {...p} kinds={GAMEDATA_SECTIONS} hits={hits} has={has} minChars={0} onText={setText} loading={q !== text.trim() || all.some((r) => r.isFetching)} />;
}
