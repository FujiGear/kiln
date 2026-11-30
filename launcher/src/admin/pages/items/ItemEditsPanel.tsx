// Kept item stat edits (Kiln.Admin item_edits_list / item_edits_set / item_edits_remove, item_edit_fields;
// docs/kiln/launcher/admin-protocol.md "Item edits and progression rules"): pick an item and a field of the items
// registry, give a value; the list of saved edits with Revert. Each field says when it applies (now, at world load, at
// the next restart); every edit is applied again at every start. Kilnwarden only (owner 11-29): its host mounts it on the
// Items page for the Kilnwarden host.
import { useMemo, useState } from "react";
import { useAdminCall, useAdminQuery } from "../../../api/admin";
import { useHostOp } from "../../catalog";
import { useT } from "../../../i18n";
import { Choice, Stepper } from "../../pick/controls";
import { ItemNamePicker } from "../../pick/ItemPicker";
import { Name, itemLabel } from "../../pick/names";
import { Badge, Button, Field, NameId, Table, toastError, toastOk } from "../../ui";

/** item_edit_fields: one editable single-value field of the items registry. */
export interface ItemEditField {
  field: string;
  type: "int" | "float" | "bool" | "enum" | "time";
  applies: "now" | "worldLoad" | "restart";
  min?: number | null;
  max?: number | null;
  unit?: string | null;
  values?: string[];
}

/** item_edits_list: one kept edit. */
export interface ItemEdit {
  item: string;
  field: string;
  value: number | boolean | string;
  applies: ItemEditField["applies"];
}

interface SetResult {
  applies: ItemEditField["applies"];
  live: { applied: boolean; reason?: string | null } | null;
  edits: ItemEdit[];
}

/** item_edits_remove: `live` is the revert of a live change made since the start (null: none); `untilRestart`: the value
 * this start read stays until the next start (a restart field, or an edit the start's registry stage read). */
interface RemoveResult {
  applies: ItemEditField["applies"];
  live: { reverted: boolean; reason?: string | null } | null;
  untilRestart: boolean;
  edits: ItemEdit[];
}

export function AppliesBadge({ applies }: { applies: ItemEditField["applies"] }) {
  const t = useT();
  return <Badge tone={applies === "restart" ? "warn" : "idle"}>{t(`admin.itemEdits.applies.${applies}`)}</Badge>;
}

export function ItemEditsPanel({ item }: { item?: string }) {
  const t = useT();
  const has = useHostOp("item_edits_list");
  // a moderator's session lists item_edits_list, not item_edits_set or item_edits_remove: the edits are listed, not changed
  const canSet = useHostOp("item_edits_set");
  const canRemove = useHostOp("item_edits_remove");
  const fields = useAdminQuery<ItemEditField[]>("item_edit_fields", {}, { enabled: has, staleTime: 600_000 });
  const list = useAdminQuery<ItemEdit[]>("item_edits_list", {}, { enabled: has });
  const set = useAdminCall<SetResult, { item: string; field: string; value: number | boolean | string }>("item_edits_set", { invalidates: ["item_edits_list"] });
  const remove = useAdminCall<RemoveResult, { item: string; field: string }>("item_edits_remove", { invalidates: ["item_edits_list"] });
  const [id, setId] = useState(item ?? "");
  const [field, setField] = useState("");
  const [value, setValue] = useState<number | boolean | string | null>(null);
  const spec = useMemo(() => (fields.data ?? []).find((f) => f.field === field) ?? null, [fields.data, field]);
  if (!has) return <p className="k-hint">{t("admin.itemEdits.noOp")}</p>;
  const save = () => {
    if (!id.trim() || !spec || value === null) return;
    set.mutate({ item: id.trim(), field: spec.field, value }, {
      onSuccess: (r) => toastOk(t("admin.itemEdits.saved"), r.applies === "restart" ? t("admin.itemEdits.atRestart")
        : r.live?.applied ? t("admin.itemEdits.appliedNow") : r.live?.reason ?? t("admin.itemEdits.atRestart")),
      onError: (e) => toastError(e),
    });
  };
  return (
    <div className="ka-item-edits">
      {canSet ? <>
      <Field label={t("admin.itemEdits.item")} hint={t("admin.itemEdits.itemHint")}>
        <ItemNamePicker aria-label={t("admin.itemEdits.item")} value={id} onChange={(name) => setId(name)} />
      </Field>
      <Field label={t("admin.itemEdits.field")} badges={spec && <AppliesBadge applies={spec.applies} />}>
        <Choice aria-label={t("admin.itemEdits.field")} value={field} onChange={(f) => { setField(f); setValue(null); }} placeholder={t("admin.itemEdits.pickField")}
          options={(fields.data ?? []).map((f) => ({ value: f.field, label: f.field }))} />
      </Field>
      {spec && (
        <Field label={t("admin.itemEdits.value")} hint={spec.min != null || spec.max != null ? t("admin.itemEdits.range", { min: spec.min ?? "", max: spec.max ?? "" }) : undefined}>
          {spec.type === "bool" ? (
            <Choice aria-label={t("admin.itemEdits.value")} value={value === null ? "" : String(value)} onChange={(v) => setValue(v === "true")}
              options={[{ value: "true", label: t("admin.itemEdits.yes") }, { value: "false", label: t("admin.itemEdits.no") }]} />
          ) : spec.type === "enum" ? (
            <Choice aria-label={t("admin.itemEdits.value")} value={typeof value === "string" ? value : ""} onChange={setValue} options={spec.values ?? []} />
          ) : (
            <Stepper label={t("admin.itemEdits.value")} value={typeof value === "number" ? value : null} integer={spec.type === "int"} min={spec.min ?? undefined} max={spec.max ?? undefined}
              step={spec.type === "int" ? 1 : 0.1} start={spec.min ?? 0} unit={spec.type === "time" ? spec.unit ?? "s" : spec.unit ?? undefined} onCommit={setValue} />
          )}
        </Field>
      )}
      <Button disabled={!spec || value === null || !id.trim() || set.isPending} onClick={save}>{t("admin.itemEdits.save")}</Button>
      </> : null}
      <Table aria-label={t("admin.itemEdits.saved")} rows={list.data ?? []} rowKey={(r) => `${r.item}|${r.field}`}
        columns={[
          // the item by a readable name (the picker above shows its real one); its debug name is only its hover title
          { key: "i", header: t("admin.itemEdits.item"), render: (r) => <NameId name={<Name label={itemLabel({ debug: r.item.replace(/^game:/i, "") })} rawId={r.item} />} /> },
          { key: "f", header: t("admin.itemEdits.field"), render: (r) => <span className="k-mono">{r.field}</span> },
          { key: "v", header: t("admin.itemEdits.value"), render: (r) => String(r.value) },
          { key: "a", header: t("admin.itemEdits.when"), render: (r) => <AppliesBadge applies={r.applies} /> },
          ...(canRemove ? [{ key: "x", header: "", width: "96px", render: (r: ItemEdit) => (
            <Button size="s" variant="ghost" disabled={remove.isPending}
              onClick={() => remove.mutate({ item: r.item, field: r.field }, { onSuccess: (res) => toastOk(t("admin.itemEdits.reverted"), res.live?.reverted && !res.untilRestart ? undefined : t("admin.itemEdits.revertRestart")), onError: (e) => toastError(e) })}>
              {t("admin.itemEdits.revert")}
            </Button>
          ) }] : []),
        ]}
        empty={t("admin.itemEdits.none")} />
    </div>
  );
}
