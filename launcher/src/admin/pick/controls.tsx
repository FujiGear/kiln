// The admin pages' value controls, for everything that is not a name: a number with its unit and step buttons
// (Stepper), one of a few (Choice: a segmented control for a handful of short words, the select above that), several
// of a few (FlagChips), and a colour (Swatches). Built from the design system's pieces (NumberInput, Select, the
// segmented control's .k-seg) and the launcher's tokens only (admin.css .ka-stepper, .ka-flagchips, .ka-swatches).
import { Minus, Plus, X } from "lucide-react";
import { useRef, type KeyboardEvent, type ReactNode } from "react";
import { useT } from "../../i18n";
import { IconButton, NumberInput, Select, cx } from "../ui";
import { stepValue, type StepRule } from "./logic";

export interface StepperProps extends StepRule {
  /** null: nothing set (the game's own value, where `nullable`) */
  value: number | null;
  onCommit: (value: number | null) => void;
  /** names the value for the buttons: "Less: Count" */
  label: string;
  /** after the box: "s", "m", "min", "×" */
  unit?: ReactNode;
  /** an empty box is "the game's value": shows `placeholder` and a button back to it */
  nullable?: boolean;
  placeholder?: string;
  disabled?: boolean;
  id?: string;
  /** the box's width in px; default by the range */
  width?: number;
}

/** A number box between a minus and a plus button, with its unit: an amount, a count, a duration, a factor. */
export function Stepper({ value, onCommit, label, unit, nullable, placeholder, disabled, id, width, ...rule }: StepperProps) {
  const t = useT();
  const step = (dir: -1 | 1) => { const v = stepValue(value, dir, rule); if (v !== value) onCommit(v); };
  const atMin = value !== null && ((rule.min !== undefined && value <= rule.min) || (rule.above !== undefined && stepValue(value, -1, rule) === value));
  const atMax = value !== null && rule.max !== undefined && value >= rule.max;
  const w = width ?? Math.min(110, 46 + 9 * String(rule.max ?? 9999).length + (rule.integer ? 0 : 14));
  return (
    <span className="ka-stepper" role="group" aria-label={label}>
      <IconButton size="s" className="ka-step" label={t("admin.pick.stepLess", { label })} icon={<Minus aria-hidden />} disabled={disabled || atMin} onClick={() => step(-1)} />
      <NumberInput id={id} aria-label={label} value={value} integer={rule.integer} min={rule.min} max={rule.max} above={rule.above} step={rule.step} placeholder={placeholder} disabled={disabled}
        onCommit={(v) => onCommit(Number.isFinite(v) ? v : null)} style={{ width: w }} />
      <IconButton size="s" className="ka-step" label={t("admin.pick.stepMore", { label })} icon={<Plus aria-hidden />} disabled={disabled || atMax} onClick={() => step(1)} />
      {unit !== undefined && unit !== null && unit !== "" ? <span className="ka-unit">{unit}</span> : null}
      {nullable && value !== null ? (
        <IconButton size="s" className="ka-step" label={t("admin.pick.stepClear", { label })} icon={<X aria-hidden />} disabled={disabled} onClick={() => onCommit(null)} />
      ) : null}
    </span>
  );
}

export interface ChoiceOption {
  value: string;
  label: ReactNode;
}

/** How many short options still fit a segmented control. */
export const SEGMENTED_MAX = 5;

/** One of a known set: a segmented control for a handful of short options (the design system's .k-seg: words with an
 *  ember line; the arrows move the choice), the select above that. A value the set does not have is kept as an
 *  option; "" is "nothing chosen yet" (no segment is on; the select shows `placeholder`). */
export function Choice({ value, onChange, options, "aria-label": aria, disabled, id, segmentedMax = SEGMENTED_MAX, placeholder }: {
  value: string; onChange: (value: string) => void; options: readonly (string | ChoiceOption)[]; "aria-label"?: string; disabled?: boolean; id?: string; segmentedMax?: number; placeholder?: string;
}) {
  const t = useT();
  const box = useRef<HTMLDivElement>(null);
  const list: ChoiceOption[] = options.map((o) => (typeof o === "string" ? { value: o, label: o } : o));
  const known = list.some((o) => o.value === value);
  const all = known || value === "" ? list : [{ value, label: value }, ...list];
  const short = all.every((o) => typeof o.label !== "string" || o.label.length <= 18);
  if (all.length > segmentedMax || !short) {
    const none = known ? [] : [{ value: "", label: placeholder ?? t("admin.pick.choose") }];
    return <Select id={id} aria-label={aria} value={value} onChange={onChange} disabled={disabled} options={[...none.filter(() => value === ""), ...all]} />;
  }
  const at = all.findIndex((o) => o.value === value);
  const key = (e: KeyboardEvent) => {
    const step = e.key === "ArrowRight" || e.key === "ArrowDown" ? 1 : e.key === "ArrowLeft" || e.key === "ArrowUp" ? -1 : 0;
    if (!step || disabled || !all.length) return;
    e.preventDefault();
    onChange(all[at < 0 ? (step > 0 ? 0 : all.length - 1) : (at + step + all.length) % all.length].value);
    requestAnimationFrame(() => box.current?.querySelector<HTMLElement>("button.on")?.focus());
  };
  return (
    <div ref={box} id={id} className="k-seg ka-seg" role="radiogroup" aria-label={aria} aria-disabled={disabled || undefined} onKeyDown={key}>
      {all.map((o, i) => (
        <button key={o.value} type="button" role="radio" aria-checked={o.value === value} tabIndex={(at < 0 ? i === 0 : i === at) ? 0 : -1} disabled={disabled}
          className={o.value === value ? "on" : ""} onClick={() => onChange(o.value)}>
          {o.label}
        </button>
      ))}
    </div>
  );
}

/** Several of a known set, each a chip that is on or off (a flag set, a list of kinds). */
export function FlagChips({ value, onChange, options, "aria-label": aria, disabled }: {
  value: readonly string[]; onChange: (value: string[]) => void; options: readonly (string | ChoiceOption)[]; "aria-label"?: string; disabled?: boolean;
}) {
  const list: ChoiceOption[] = options.map((o) => (typeof o === "string" ? { value: o, label: o } : o));
  // a value the set does not name stays visible (and can be switched off)
  const extra = value.filter((v) => !list.some((o) => o.value === v)).map((v) => ({ value: v, label: v }));
  const on = new Set(value);
  return (
    <span className="ka-flagchips" role="group" aria-label={aria}>
      {[...list, ...extra].map((o) => (
        <button key={o.value} type="button" className={cx("ka-flagchip", on.has(o.value) && "on")} aria-pressed={on.has(o.value)} disabled={disabled}
          onClick={() => onChange(on.has(o.value) ? value.filter((v) => v !== o.value) : [...value, o.value])}>
          {o.label}
        </button>
      ))}
    </span>
  );
}

/** The team colours offered first (the game's and Kiln's markers read well on all of them). */
export const SWATCHES = ["#e5484d", "#f76b15", "#ffc53d", "#46a758", "#12a594", "#3e63dd", "#8e4ec6", "#d6409f", "#978365", "#8b8d98"] as const;

/** A colour: a row of swatches and, for any other, the browser's own colour picker. `#rrggbb`. */
export function Swatches({ value, onChange, "aria-label": aria, colors = SWATCHES, disabled }: {
  value: string; onChange: (hex: string) => void; "aria-label"?: string; colors?: readonly string[]; disabled?: boolean;
}) {
  const t = useT();
  const cur = value.toLowerCase();
  const custom = !colors.some((c) => c.toLowerCase() === cur);
  // a grid whose rows are as even as they can be (11 swatches: 6 and 5), so the last one never stands alone
  const n = colors.length + 1;
  const columns = Math.ceil(n / Math.ceil(n / 6));
  return (
    <span className="ka-swatches" role="radiogroup" aria-label={aria} style={{ gridTemplateColumns: `repeat(${columns}, 28px)` }}>
      {colors.map((c) => (
        <button key={c} type="button" role="radio" aria-checked={c.toLowerCase() === cur} aria-label={c} title={c} className={cx("ka-swatch", c.toLowerCase() === cur && "on")}
          disabled={disabled} style={{ background: c }} onClick={() => onChange(c)} />
      ))}
      <label className={cx("ka-swatch ka-swatch-custom", custom && "on")} title={t("admin.pick.swatchCustom")} style={custom && /^#[0-9a-f]{6}$/i.test(value) ? { background: value } : undefined}>
        <input type="color" aria-label={t("admin.pick.swatchCustom")} value={/^#[0-9a-f]{6}$/i.test(value) ? value : "#3e63dd"} disabled={disabled} onChange={(e) => onChange(e.target.value)} />
      </label>
    </span>
  );
}
