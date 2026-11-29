// Typed field editors: what a value is edited with, from its schema, instead of a text box that takes anything.
//   - a field of the content registries (content_fields / content_entry: the game's own reflection): contentSpec;
//   - a field of the game data (template_fields' type, or the value's own shape in gamedata_get's JSON): gameDataSpec;
//   - TypedInput draws the control: a switch, a choice, chips, a slider (a small whole range) or a stepper with the
//     type's range and unit, rows for a list (ListRows), and for what has no shape here the raw JSON box (advanced).
// Pure parts (specs, parsing, flattening) are tested in unit/admin-pick-fields.test.tsx.
import { X } from "lucide-react";
import { useEffect, useMemo, useRef, useState, type ReactNode } from "react";
import { useT } from "../../i18n";
import type { ContentField } from "../types";
import { Button, IconButton, JsonView, NumberInput, Slider, TextInput, Toggle, toastError } from "../ui";
import { Choice, FlagChips, Stepper } from "./controls";
import { SETTLE_MS, Settle } from "./logic";

export type ValueSpec =
  | { kind: "bool" }
  | { kind: "enum"; options: string[] }
  | { kind: "flags"; options: string[] }
  | { kind: "int" | "float" | "time"; min?: number; max?: number; step?: number; unit?: string }
  | { kind: "text" }
  | { kind: "list"; of: "text" | "number" }
  | { kind: "json" }
  | { kind: "readonly" };

/** The range of the game's whole-number types by name (`uint16`, `keen::sint8`); null for anything else. */
export function intRange(type: string): { min: number; max: number } | null {
  const m = /^(?:keen::)?(u|s)?int(8|16|32)$/i.exec(type.trim());
  if (!m) return null;
  const bits = Number(m[2]);
  return m[1]?.toLowerCase() === "u" ? { min: 0, max: 2 ** bits - 1 } : { min: -(2 ** (bits - 1)), max: 2 ** (bits - 1) - 1 };
}

/** How a field of a content registry is edited (content_set takes a number, true/false, an enum's name or a flag
 *  list). A field the server cannot set (a reference, a text id, read-only) is shown only. */
export function contentSpec(f: ContentField): ValueSpec {
  if (!f.writable) return { kind: "readonly" };
  if (f.enumKind === "enum") return { kind: "enum", options: f.options ?? [] };
  if (f.enumKind === "flags") return { kind: "flags", options: f.options ?? [] };
  if (f.valueType === "bool") return { kind: "bool" };
  if (f.valueType === "int") return { kind: "int", ...(intRange(f.type) ?? {}), step: 1 };
  if (f.valueType === "float") return { kind: "float" };
  if (f.valueType === "time") return { kind: "time", min: 0, step: 0.25, unit: "s" };
  return { kind: "text" };
}

/** A content value's text ("true", "500", "0.75s", "Hair, Beard", "Rare") as the value its editor holds. */
export function parseContentValue(spec: ValueSpec, text: string | undefined): unknown {
  const s = String(text ?? "");
  switch (spec.kind) {
    case "bool": return s === "true";
    case "int": case "float": return s.trim() === "" ? null : Number(s);
    case "time": return s.trim() === "" ? null : Number(s.replace(/s$/, ""));
    case "flags": return s.split(",").map((x) => x.trim()).filter(Boolean);
    default: return s;
  }
}

/** An editor's value as content_set takes it (a flag list as its names joined by commas). */
export function toContentValue(spec: ValueSpec, value: unknown): string | number | boolean {
  if (spec.kind === "flags") return (Array.isArray(value) ? value : []).join(",");
  if (spec.kind === "bool") return value === true;
  if (spec.kind === "int" || spec.kind === "float" || spec.kind === "time") return Number(value);
  return String(value ?? "");
}

/** How a game data value is edited (gamedata_set takes pack JSON): by the field's type where the game names one, else
 *  by the value's own shape. What has no shape here (an object, a list of objects, nothing) is raw JSON. */
export function gameDataSpec(type: string, value: unknown): ValueSpec {
  const t = type.replace(/^keen::/, "").toLowerCase();
  if (typeof value === "boolean" || t === "bool") return { kind: "bool" };
  if (typeof value === "number") {
    if (t === "time") return { kind: "time", step: 0.25, unit: "s" };
    const range = intRange(type);
    if (range) return { kind: "int", ...range, step: 1 };
    if (/float|double/.test(t) || !Number.isInteger(value)) return { kind: "float" };
    return { kind: "int", step: 1 };
  }
  if (typeof value === "string") return { kind: "text" };
  if (Array.isArray(value)) {
    if (value.every((v) => typeof v === "number") && value.length) return { kind: "list", of: "number" };
    if (value.every((v) => typeof v === "string")) return { kind: "list", of: "text" };
  }
  return { kind: "json" };
}

/** A fraction's step where its schema gives none: by the value's size (0.75 -> 0.05, 2.5 -> 0.1, 40 -> 1, 250 -> 5). */
export function floatStep(value: number | null): number {
  const a = Math.abs(value ?? 0);
  return a < 1 ? 0.05 : a < 10 ? 0.1 : a < 100 ? 1 : 5;
}

const plain = (v: unknown) => v === null || typeof v !== "object";

/** An entry's JSON as rows, one per leaf; a list of plain values is one row (it is edited as rows of its own). */
export function flattenJson(value: unknown, path = ""): { path: string; value: unknown }[] {
  if (plain(value)) return [{ path, value }];
  if (Array.isArray(value)) {
    if (value.every(plain)) return [{ path, value }];
    return value.flatMap((v, i) => flattenJson(v, `${path}[${i}]`));
  }
  const keys = Object.keys(value as object);
  if (!keys.length) return [{ path, value }];
  return keys.flatMap((k) => flattenJson((value as Record<string, unknown>)[k], path ? `${path}.${k}` : k));
}

/** A whole game data entry as rows: gamedata_get with path "" answers the entry's node (GameDataEntry.GetJson:
 *  `{path, type, value, address}`, the entry in `value`), so the rows are its value's leaves, with the paths
 *  gamedata_set takes. A variant list's `$type` is shown, not set. */
export function entryLeaves(answer: unknown): { path: string; value: unknown; writable: boolean }[] {
  const node = answer !== null && typeof answer === "object" && !Array.isArray(answer) && "path" in answer && "type" in answer && "value" in answer;
  const body = node ? (answer as { value: unknown }).value : answer;
  if (body === undefined) return [];
  return flattenJson(body).filter((r) => r.path).map((r) => ({ ...r, writable: !/(^|[.\]])\$[^.[\]]*$/.test(r.path) }));
}

export const sameValue = (a: unknown, b: unknown) => JSON.stringify(a) === JSON.stringify(b);

/** A value as an admin reads it: a list of plain values with commas, a text as it is, anything else as JSON. */
export function showValue(v: unknown): string {
  if (typeof v === "string") return v;
  if (Array.isArray(v) && v.every(plain)) return v.map(String).join(", ");
  return JSON.stringify(v) ?? "";
}

/** A text box that keeps what is typed until Enter or leaving it (so a half-typed value is never sent). */
function CommitText({ value, onCommit, mono, disabled, placeholder, width, "aria-label": aria }: { value: string; onCommit: (v: string) => void; mono?: boolean; disabled?: boolean; placeholder?: string; width?: number; "aria-label"?: string }) {
  const [text, setText] = useState(value);
  useEffect(() => setText(value), [value]);
  const commit = () => { if (text !== value) onCommit(text); };
  return (
    <TextInput aria-label={aria} mono={mono} value={text} disabled={disabled} placeholder={placeholder} spellCheck={false} style={width ? { width } : undefined}
      onChange={(e) => setText(e.target.value)} onBlur={commit} onKeyDown={(e) => { if (e.key === "Enter") { e.preventDefault(); commit(); } if (e.key === "Escape") setText(value); }} />
  );
}

/** A list of plain values as rows: each with its remove button, and a row that adds one. */
export function ListRows({ value, of, onChange, disabled, "aria-label": aria }: { value: readonly (string | number)[]; of: "text" | "number"; onChange: (v: (string | number)[]) => void; disabled?: boolean; "aria-label"?: string }) {
  const t = useT();
  const [draft, setDraft] = useState("");
  const set = (i: number, v: string | number) => onChange(value.map((x, j) => (j === i ? v : x)));
  const add = () => {
    const s = draft.trim();
    if (!s) return;
    if (of === "number" && !Number.isFinite(Number(s))) return toastError({ message: t("admin.content.needNumber") });
    onChange([...value, of === "number" ? Number(s) : s]);
    setDraft("");
  };
  return (
    <div className="ka-listrows" role="group" aria-label={aria}>
      {value.map((v, i) => (
        <span key={i} className="ka-listrow">
          {of === "number"
            ? <NumberInput aria-label={`${aria ?? ""} ${i + 1}`.trim()} value={Number(v)} disabled={disabled} onCommit={(n) => set(i, n)} style={{ width: 110 }} />
            : <CommitText aria-label={`${aria ?? ""} ${i + 1}`.trim()} value={String(v)} disabled={disabled} mono onCommit={(s) => (s.trim() ? set(i, s.trim()) : onChange(value.filter((_, j) => j !== i)))} />}
          <IconButton size="s" label={t("admin.pick.removeRow", { value: String(v) })} icon={<X aria-hidden />} disabled={disabled} onClick={() => onChange(value.filter((_, j) => j !== i))} />
        </span>
      ))}
      <span className="ka-listrow">
        <TextInput aria-label={t("admin.pick.addRow")} placeholder={t("admin.pick.addRow")} mono value={draft} disabled={disabled} inputMode={of === "number" ? "decimal" : undefined} spellCheck={false}
          onChange={(e) => setDraft(e.target.value)} onKeyDown={(e) => { if (e.key === "Enter") { e.preventDefault(); add(); } }} />
        <Button size="s" disabled={disabled || !draft.trim()} onClick={add}>{t("common.add")}</Button>
      </span>
    </div>
  );
}

export interface TypedInputProps {
  spec: ValueSpec;
  /** boolean, number (null: none), string, or a list, by the spec's kind */
  value: unknown;
  /** a new value: at once for a switch, a choice and chips; for a number or a text when it is entered */
  onChange: (value: unknown) => void;
  disabled?: boolean;
  "aria-label"?: string;
}

/** The control for one value, by its spec. */
export function TypedInput({ spec, value, onChange, disabled, "aria-label": aria }: TypedInputProps): ReactNode {
  const t = useT();
  const label = aria ?? "";
  switch (spec.kind) {
    case "bool":
      return <Toggle aria-label={label} checked={value === true} disabled={disabled} onChange={onChange} label={value === true ? t("admin.pick.on") : t("admin.pick.off")} />;
    case "enum":
      return <Choice aria-label={label} value={typeof value === "string" ? value : ""} onChange={onChange} options={spec.options} disabled={disabled} />;
    case "flags":
      return <FlagChips aria-label={label} value={Array.isArray(value) ? (value as string[]) : []} onChange={onChange} options={spec.options} disabled={disabled} />;
    case "int":
    case "float":
    case "time": {
      const n = typeof value === "number" && Number.isFinite(value) ? value : null;
      // a small whole range (a byte, a percentage) reads best as a slider; anything wider as a stepper
      if (spec.kind === "int" && spec.min !== undefined && spec.max !== undefined && spec.max - spec.min <= 255 && n !== null)
        return <Slider aria-label={label} value={n} min={spec.min} max={spec.max} step={spec.step ?? 1} integer disabled={disabled} onCommit={onChange} />;
      return <Stepper label={label} value={n} integer={spec.kind === "int"} min={spec.min} max={spec.max} step={spec.step ?? (spec.kind === "int" ? 1 : floatStep(n))} unit={spec.unit} disabled={disabled}
        onCommit={(v) => { if (v !== null) onChange(v); }} />;
    }
    case "list":
      return <ListRows aria-label={label} value={Array.isArray(value) ? (value as (string | number)[]) : []} of={spec.of} onChange={onChange} disabled={disabled} />;
    case "json":
      return <CommitText aria-label={label} mono value={JSON.stringify(value) ?? ""} disabled={disabled} width={260}
        onCommit={(s) => { try { onChange(JSON.parse(s)); } catch { toastError({ message: t("admin.pick.badJson") }); } }} />;
    case "readonly":
      return <span className="k-mono k-muted">{showValue(value)}</span>;
    default:
      return <CommitText aria-label={label} value={String(value ?? "")} disabled={disabled} width={200} onCommit={onChange} />;
  }
}

/** A TypedInput whose value is applied to the server as it is changed (Content, Game data: no Set button), through
 *  ./logic.ts Settle: the control shows a change at once, and `send` gets it once the changes stop for a moment, or
 *  when the focus leaves the control or the control goes (another entry, another page). One call at a time; a value
 *  clicked there and back again sends nothing. */
export function LiveInput({ value, send, ...rest }: Omit<TypedInputProps, "onChange"> & { send: (value: unknown) => Promise<unknown> }) {
  // what the control shows while a change waits or is on its way; `done`: sent, until the server's value comes back
  // (or, where nothing comes back, a failed call, a moment later)
  const [draft, setDraft] = useState<{ v: unknown; done?: boolean } | null>(null);
  const cur = useRef(value);
  cur.current = draft ? draft.v : value;
  const out = useRef(send);
  out.current = send;
  const settle = useMemo(() => new Settle<unknown>({ ms: SETTLE_MS, send: (v) => out.current(v), current: () => cur.current, same: sameValue, idle: () => setDraft((d) => (d ? { ...d, done: true } : d)) }), []);
  useEffect(() => () => settle.flush(), [settle]);
  useEffect(() => { setDraft((d) => (d?.done ? null : d)); }, [value]);
  useEffect(() => {
    if (!draft?.done) return;
    const id = setTimeout(() => setDraft((d) => (d?.done ? null : d)), 1500);
    return () => clearTimeout(id);
  }, [draft]);
  return (
    <span className="ka-live" onBlur={(e) => { if (!e.currentTarget.contains(e.relatedTarget as Node | null)) settle.flush(); }}>
      <TypedInput {...rest} value={draft ? draft.v : value} onChange={(v) => { setDraft({ v }); settle.change(v); }} />
    </span>
  );
}

/** Raw JSON as an advanced view: closed until asked for. */
export function AdvancedJson({ value, open: depth, label }: { value: unknown; open?: number; label?: string }) {
  const t = useT();
  const [open, setOpen] = useState(false);
  return (
    <div className="ka-advanced">
      <button type="button" className="k-link" aria-expanded={open} onClick={() => setOpen(!open)}>{label ?? t("admin.pick.advancedJson")}</button>
      {open ? <JsonView value={value} open={depth} /> : null}
    </div>
  );
}
