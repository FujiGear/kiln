// The permission node picker: the nodes the server's mods registered (permissions_get's `nodes`), each with what it
// does and who may use it by default, plus a mod's whole set (`mod.*`) and everything (`*`). A node typed as it is
// still works (a mod that is not loaded now).
import { useMemo } from "react";
import { useT } from "../../i18n";
import type { PermissionsModel } from "../types";
import { EntityPicker } from "./EntityPicker";
import { Tile } from "./icons";
import type { PickOption } from "./logic";

type NodeRow = NonNullable<PermissionsModel["nodes"]>[number];
const LEVEL_TONE: Record<string, string> = { everyone: "ok", admin: "warn", console: "err" };

/** The nodes as the picker lists them: the registered ones, then each mod's `mod.*`, then `*`. */
export function nodeOptions(nodes: readonly NodeRow[], words: { everyNodeOf: (mod: string) => string; everyNode: string }): PickOption<NodeRow>[] {
  const out: PickOption<NodeRow>[] = nodes.map((n) => ({
    id: n.node, name: n.node, sub: n.description || n.owner || undefined,
    tags: n.level ? [{ label: String(n.level).toLowerCase(), tone: LEVEL_TONE[String(n.level).toLowerCase()] ?? "idle" }] : [],
    keywords: `${n.description ?? ""} ${n.owner ?? ""}`, data: n,
  }));
  for (const mod of [...new Set(nodes.map((n) => n.node.split(".")[0]))]) out.push({ id: `${mod}.*`, name: `${mod}.*`, sub: words.everyNodeOf(mod) });
  out.push({ id: "*", name: "*", sub: words.everyNode });
  return out;
}

const icon = () => <Tile kind="node" size={32} />;

export function NodePicker({ nodes, value, onChange, placeholder, id, "aria-label": aria }: { nodes: readonly NodeRow[]; value: string; onChange: (node: string) => void; placeholder?: string; id?: string; "aria-label"?: string }) {
  const t = useT();
  const options = useMemo(() => nodeOptions(nodes, { everyNodeOf: (mod) => t("admin.permissions.everyNodeOf", { mod }), everyNode: t("admin.permissions.everyNode") }), [nodes, t]);
  return (
    <EntityPicker<NodeRow>
      id={id}
      aria-label={aria}
      value={value}
      onChange={(node) => onChange(node)}
      options={options}
      normalizeRaw={(s) => s.trim().toLowerCase() || null}
      renderIcon={icon}
      placeholder={placeholder ?? t("admin.pick.node.placeholder")}
      rawPlaceholder={t("admin.pick.node.raw")}
    />
  );
}
