// The creature picker: the server's creature catalog (Kiln.Admin's creature_catalog: every template and every variant
// a mod registered) as a searchable list, wherever a page wants a creature: a spawner, "Summon now", a raid group's
// lines, the Spawn page. It shows the display name (the template name only as its hover title), the kind (the list's groups),
// the level and whether it is a boss, with the creature's picture (./icons.tsx CreatureIcon: the host's portrait, else a
// glyph of its kind or type). Stored by template name (`by="name"`: what creature_spawn, spawners_set and
// groups_set take) or by template GUID (`by="guid"`: the Spawn page's `spawn` op).
// Without the catalog (an older Kiln.Admin, a role whose session does not list the op) and without a list of the
// page's own, it is the text box it replaced, with a hint (EntityPicker `unavailable`).
// A host with a creature browser of its own (AdminHost.creatureBrowse, since 0.2.0-dev.32.17: Kilnwarden's) gets a
// "Browse" button in the picker's row; the answer goes in through the picker's own onChange, and its level, health and
// damage through `onStrength` where the form has them (a spawner, Summon now, a raid group's line).
import { LayoutGrid } from "lucide-react";
import { useMemo, useRef, useState } from "react";
import { adminHost, useAdminQuery, useHasOp, type AdminCreatureBrowseResult } from "../../api/admin";
import { t as tr, useT } from "../../i18n";
import { Button, toastError } from "../ui";
import { EntityPicker } from "./EntityPicker";
import { CreatureIcon } from "./icons";
import type { PickOption, PickTag } from "./logic";
import { creatureLabel, type Label } from "./names";

/** A row of creature_catalog (Ops.Creatures.cs); a page's own list needs the GUID and the template name only. */
export interface CreatureRow {
  guid: string;
  /** the template's name, or a variant's id */
  name: string;
  display?: string;
  kind?: string;
  faction?: string;
  level?: number;
  levelMax?: number;
  boss?: boolean;
  /** a variant a mod registered at run time */
  runtime?: boolean;
}

const GUID = /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/i;
const KINDS = ["enemy", "wildlife", "animal", "villager"];
const kindLabel = (k: string | undefined) => tr(`admin.pick.creature.kind.${k && KINDS.includes(k) ? k : "misc"}`);

/** The catalog as the picker lists it: enemies, wildlife, animals, villagers, each by name; a template once. */
export function creatureOptions(rows: readonly CreatureRow[], by: "name" | "guid" = "name"): PickOption<CreatureRow>[] {
  const seen = new Set<string>();
  const out: PickOption<CreatureRow>[] = [];
  for (const c of rows) {
    const id = by === "guid" ? c.guid : c.name;
    if (!id || seen.has(id.toLowerCase())) continue;
    seen.add(id.toLowerCase());
    const tags: PickTag[] = [];
    if (c.level) tags.push({ label: c.levelMax && c.levelMax !== c.level ? tr("admin.pick.creature.levels", { min: c.level, max: c.levelMax }) : tr("admin.pick.creature.level", { level: c.level }) });
    if (c.boss) tags.push({ label: tr("admin.pick.creature.boss"), tone: "ember" });
    if (c.runtime) tags.push({ label: tr("admin.pick.creature.modded"), tone: "info" });
    // what players call it (the catalog's display name); a template name is never drawn, only the hover title
    const shown = creatureLabel(c);
    out.push({
      id, name: shown.name, guess: shown.guess, ref: c.name, tags, group: kindLabel(c.kind), icon: c.name, aliases: [c.name, c.guid],
      keywords: `${c.guid} ${c.faction ?? ""} ${c.kind ?? ""}`, data: c,
    });
  }
  const rank = (o: PickOption<CreatureRow>) => { const i = KINDS.indexOf(o.data?.kind ?? ""); return i < 0 ? KINDS.length : i; };
  return out.sort((a, b) => rank(a) - rank(b) || a.name.localeCompare(b.name) || a.id.localeCompare(b.id));
}

/** A creature's level and its health and damage factors as a form keeps them: null is the game's own value; a key
 *  left out stays as it is. */
export interface CreatureStrength {
  level?: number | null;
  health?: number | null;
  damage?: number | null;
}

/** What a host browser's answer (AdminHost.creatureBrowse) puts into a picker: the id it stores (`by`: the template
 *  name or variant id, or the GUID; where the answer has the other one only, looked up in `rows`; null: neither, and the
 *  creature stays), its row where the list has it, and the strength the answer sets where the form has one
 *  (`hasStrength`; else null). A GUID picker takes a GUID answer as it is; else it looks the answer's template (or,
 *  where no row has that, the name in its GUID field) up in the rows' template names: written exactly so first,
 *  then in any case, and only where that name is one creature's (two GUIDs: no guess). It never stores a name as a
 *  GUID. Strength that is not a finite number or null is left out; the form checks the rest when it saves, as it
 *  checks a typed value. */
export function browseAnswer(a: AdminCreatureBrowseResult, by: "name" | "guid", rows: readonly CreatureRow[], hasStrength: boolean): { id: string | null; row?: CreatureRow; strength: CreatureStrength | null } {
  const text = (v: unknown) => (typeof v === "string" ? v.trim() : "");
  const key = (r: CreatureRow, k: "name" | "guid") => (r[k] ?? "").toLowerCase();
  const find = (k: "name" | "guid", v: string) => (v ? rows.find((r) => key(r, k) === v.toLowerCase()) : undefined);
  // the template GUID of the one creature named `n`; null: two creatures have that name; undefined: none has it
  const guidOf = (n: string): string | null | undefined => {
    if (!n) return undefined;
    for (const same of [(r: CreatureRow) => r.name === n, (r: CreatureRow) => key(r, "name") === n.toLowerCase()]) {
      const hits = rows.filter((r) => same(r) && GUID.test(r.guid ?? ""));
      if (new Set(hits.map((r) => r.guid.toLowerCase())).size > 1) return null;
      if (hits.length) return hits[0].guid;
    }
    return undefined;
  };
  const template = text(a.template), guid = text(a.guid);
  let id: string | null;
  if (by === "guid") {
    const named = guidOf(template);
    id = GUID.test(guid) ? guid : named !== undefined ? named : guidOf(guid) ?? null;
  } else id = template || find("guid", guid)?.name || null;
  let strength: CreatureStrength | null = null;
  if (hasStrength) {
    strength = {};
    for (const k of ["level", "health", "damage"] as const) {
      const v: unknown = a[k];
      if (v === null || (typeof v === "number" && Number.isFinite(v))) strength[k] = v;
    }
  }
  return { id, row: id ? find(by, id) : undefined, strength };
}

export interface CreaturePickerProps {
  /** a template name or variant id (`by="name"`), or a template GUID (`by="guid"`); "": none */
  value: string;
  onChange: (id: string, row?: CreatureRow) => void;
  /** the form's level, health and damage, where it has them: a host browser's answer sets them through this (and its
   *  browser is told the form has them). Absent: the answer's are ignored */
  onStrength?: (v: CreatureStrength) => void;
  by?: "name" | "guid";
  /** creatures the page knows besides the server's catalog (a local catalog, the types the server has seen) */
  extra?: readonly CreatureRow[];
  placeholder?: string;
  disabled?: boolean;
  id?: string;
  "aria-label"?: string;
}

/** A creature's tile: its portrait where the host has one (AdminHost.creatureIconsRoot), else its kind's glyph; a boss
 *  and a mod's creature with their own edge. */
const icon = (o: PickOption<CreatureRow>) => <CreatureIcon creature={o.data} modded={o.data?.runtime} />;

/** "Browse": the host's creature browser (AdminHost.creatureBrowse) for one picker. Asks with the picker's value when
 *  clicked; the answer goes to the picker's newest props (the catalog may have come in while the browser was open). */
function BrowseButton({ browse, by, value, rows, onChange, onStrength, disabled }: {
  browse: NonNullable<ReturnType<typeof adminHost>["creatureBrowse"]>;
  by: "name" | "guid";
  value: string;
  rows: readonly CreatureRow[];
  onChange: (id: string, row?: CreatureRow) => void;
  onStrength?: (v: CreatureStrength) => void;
  disabled?: boolean;
}) {
  const t = useT();
  const [busy, setBusy] = useState(false);
  const now = useRef({ by, rows, onChange, onStrength });
  now.current = { by, rows, onChange, onStrength };
  const open = async () => {
    setBusy(true);
    try {
      const current = value.trim();
      const a = await browse({ ...(current ? { current } : {}), byGuid: by === "guid", hasStrength: !!onStrength });
      if (!a) return;
      const p = now.current;
      const r = browseAnswer(a, p.by, p.rows, !!p.onStrength);
      if (r.id !== null) p.onChange(r.id, r.row);
      else if (p.by === "guid") toastError({ message: t("admin.pick.creature.noTemplateId") });
      if (r.strength && Object.keys(r.strength).length) p.onStrength?.(r.strength);
    } catch (e) {
      toastError(e);
    } finally {
      setBusy(false);
    }
  };
  return (
    <Button size="s" className="ka-browsebtn" disabled={disabled || busy} aria-busy={busy || undefined} title={t("admin.pick.creature.browseTitle")} onClick={() => void open()}>
      <LayoutGrid aria-hidden />{t("admin.pick.creature.browse")}
    </Button>
  );
}

/** The picker over rows somebody else fetched. `has`: the server serves creature_catalog to this session. */
export function CreaturePickerView({ rows, has, loading, by = "name", value, onChange, onStrength, placeholder, ...rest }: Omit<CreaturePickerProps, "extra"> & { rows: readonly CreatureRow[]; has: boolean; loading?: boolean }) {
  const t = useT();
  const options = useMemo(() => creatureOptions(rows, by), [rows, by, t]); // eslint-disable-line react-hooks/exhaustive-deps
  const browse = adminHost().creatureBrowse;
  return (
    <EntityPicker<CreatureRow>
      {...rest}
      value={value}
      onChange={(id, o) => onChange(id, o?.data)}
      actions={browse ? <BrowseButton browse={browse} by={by} value={value} rows={rows} onChange={onChange} onStrength={onStrength} disabled={rest.disabled} /> : undefined}
      options={options}
      loading={loading}
      renderIcon={icon}
      emptyHint={t("admin.pick.creature.emptyHint")}
      unavailable={!has && !options.length}
      unavailableHint={by === "guid" ? undefined : t("admin.pick.creature.noCatalog")}
      placeholder={placeholder ?? t("admin.pick.creature.placeholder")}
      rawPlaceholder={by === "guid" ? t("admin.spawn.pasteGuid") : t("admin.spawners.whatPlaceholder")}
    />
  );
}

const NO_ROWS: readonly CreatureRow[] = [];

/** The server's catalog: `has` is false where the session does not list creature_catalog, and where the op answers
 *  with an error (no catalog either). One query, shared by every picker of the page. */
export function useCreatureRows(): { rows: readonly CreatureRow[]; has: boolean; loading: boolean } {
  const has = useHasOp("creature_catalog");
  const cat = useAdminQuery<CreatureRow[]>("creature_catalog", {}, { enabled: has, staleTime: 60_000 });
  return { rows: cat.data ?? NO_ROWS, has: has && !cat.error, loading: has && cat.isLoading };
}

/** The picker over the server's catalog (and the page's own rows, when it has some). */
export function CreaturePicker({ extra, ...rest }: CreaturePickerProps) {
  const cat = useCreatureRows();
  const rows = useMemo(() => (extra?.length ? [...cat.rows, ...extra] : cat.rows), [cat.rows, extra]);
  return <CreaturePickerView {...rest} rows={rows} has={cat.has} loading={cat.loading} />;
}

/** A stored creature id as what players call it, for lists that only show it: the catalog's display name; where the
 *  catalog has none (or does not know the id), a guess from the template name, marked as one (draw it with <Name>).
 *  One catalog query for the page (the pickers on it share it). */
export function useCreatureLabel(by: "name" | "guid" = "name"): (id: string) => Label {
  const { rows } = useCreatureRows();
  return useMemo(() => {
    const known = new Map<string, Label>();
    for (const c of rows) known.set((by === "guid" ? c.guid : c.name).toLowerCase(), creatureLabel(c));
    return (id: string) => known.get(id.toLowerCase()) ?? creatureLabel({ name: id });
  }, [rows, by]);
}

/** As useCreatureLabel, the name alone (a title, a tooltip, a toast). */
export function useCreatureName(by: "name" | "guid" = "name"): (id: string) => string {
  const label = useCreatureLabel(by);
  return useMemo(() => (id: string) => label(id).name, [label]);
}
