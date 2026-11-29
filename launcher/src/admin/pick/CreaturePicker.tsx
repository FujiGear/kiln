// The creature picker: the server's creature catalog (Kiln.Admin's creature_catalog: every template and every variant
// a mod registered) as a searchable list, wherever a page wants a creature: a spawner, "Summon now", a raid group's
// lines, the Spawn page. It shows the display name, the template name in small text, the kind (the list's groups),
// the level and whether it is a boss, with the creature's picture (./icons.tsx CreatureIcon: the host's portrait, else a
// glyph of its type). Stored by template name (`by="name"`: what creature_spawn, spawners_set and
// groups_set take) or by template GUID (`by="guid"`: the Spawn page's `spawn` op).
// Without the catalog (an older Kiln.Admin, a role whose session does not list the op) and without a list of the
// page's own, it is the text box it replaced, with a hint (EntityPicker `unavailable`).
import { useMemo } from "react";
import { useAdminQuery, useHasOp } from "../../api/admin";
import { t as tr, useT } from "../../i18n";
import { prettyTemplate } from "../catalog";
import { EntityPicker } from "./EntityPicker";
import { CreatureIcon } from "./icons";
import type { PickOption, PickTag } from "./logic";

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
    out.push({
      id, name: c.display || prettyTemplate(c.name), sub: c.name, tags, group: kindLabel(c.kind),
      keywords: `${c.guid} ${c.faction ?? ""} ${c.kind ?? ""}`, data: c,
    });
  }
  const rank = (o: PickOption<CreatureRow>) => { const i = KINDS.indexOf(o.data?.kind ?? ""); return i < 0 ? KINDS.length : i; };
  return out.sort((a, b) => rank(a) - rank(b) || a.name.localeCompare(b.name) || a.id.localeCompare(b.id));
}

export interface CreaturePickerProps {
  /** a template name or variant id (`by="name"`), or a template GUID (`by="guid"`); "": none */
  value: string;
  onChange: (id: string, row?: CreatureRow) => void;
  by?: "name" | "guid";
  /** creatures the page knows besides the server's catalog (a local catalog, the types the server has seen) */
  extra?: readonly CreatureRow[];
  placeholder?: string;
  disabled?: boolean;
  id?: string;
  "aria-label"?: string;
}

const creatureIcon = (o: PickOption<CreatureRow>) => <CreatureIcon creature={o.data} size={26} />;

/** The picker over rows somebody else fetched. `has`: the server serves creature_catalog to this session. */
export function CreaturePickerView({ rows, has, loading, by = "name", value, onChange, placeholder, ...rest }: Omit<CreaturePickerProps, "extra"> & { rows: readonly CreatureRow[]; has: boolean; loading?: boolean }) {
  const t = useT();
  const options = useMemo(() => creatureOptions(rows, by), [rows, by, t]); // eslint-disable-line react-hooks/exhaustive-deps
  return (
    <EntityPicker<CreatureRow>
      {...rest}
      value={value}
      onChange={(id, o) => onChange(id, o?.data)}
      options={options}
      loading={loading}
      unavailable={!has && !options.length}
      unavailableHint={by === "guid" ? undefined : t("admin.pick.creature.noCatalog")}
      placeholder={placeholder ?? t("admin.pick.creature.placeholder")}
      rawPlaceholder={by === "guid" ? t("admin.spawn.pasteGuid") : t("admin.spawners.whatPlaceholder")}
      renderIcon={creatureIcon}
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

/** A stored creature id as its name (the catalog's display name; the id itself where the catalog has none), for
 *  lists that only show it. One catalog query for the page (the pickers on it share it). */
export function useCreatureName(by: "name" | "guid" = "name"): (id: string) => string {
  const { rows } = useCreatureRows();
  return useMemo(() => {
    const names = new Map<string, string>();
    for (const c of rows) names.set((by === "guid" ? c.guid : c.name).toLowerCase(), c.display || prettyTemplate(c.name));
    return (id: string) => names.get(id.toLowerCase()) ?? id;
  }, [rows, by]);
}
