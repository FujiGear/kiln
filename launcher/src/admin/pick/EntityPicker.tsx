// The admin pages' picker: one searchable list for everything that has a known set (creatures, items, players, entries,
// nodes), instead of a text box that wants an id. The base of ./CreaturePicker.tsx, ./ItemPicker.tsx and the others.
//
// It is the ARIA combobox: a text box (role combobox) that owns a list (listbox, groups, options). The box shows the
// stored id's name, with the id itself in small text under it. Typing narrows the list; the arrows move through it,
// Enter picks, Esc closes it (./logic.ts keyStep). Free text stays possible everywhere:
//   - a row "Use ... as typed" takes what was typed as a raw id, and so does leaving the box with a pasted id in it;
//   - the "#" button turns the picker into a plain id box ("Advanced: paste a raw id") and back;
//   - where the server has no list at all (`unavailable`: an older Kiln.Admin, a role without the op) it is that plain
//     box with a hint, as before the picker.
// Looks: the design system's input and the suggestion list's classes (admin.css .ka-suggest), plus .ka-pick-*; only
// the launcher's --k-* tokens, so a host's theme layer styles it.
import { Hash, List as ListIcon } from "lucide-react";
import { useEffect, useId, useMemo, useRef, useState, type KeyboardEvent, type ReactNode } from "react";
import { useT } from "../../i18n";
import { IconButton, TextInput, cx } from "../ui";
import { fold, groupOptions, keyStep, optionFor, pickOnBlur, rankOptions, type ListState, type PickOption, type PickTag } from "./logic";

export interface EntityPickerProps<T = unknown> {
  /** the stored id ("": nothing chosen) */
  value: string;
  /** a pick from the list (with its option), a raw id as typed (no option), or "" (cleared) */
  onChange: (id: string, option?: PickOption<T>) => void;
  /** what the list holds: everything (the picker narrows it), or with `ranked` a server's answer for the typed text */
  options: readonly PickOption<T>[];
  /** the stored id's entry when the caller knows it and `options` may not hold it (a server search); default: looked
   *  up in `options` */
  selected?: PickOption<T> | null;
  /** the typed text, for a caller that searches on the server ("" when the box is left) */
  onQuery?: (text: string) => void;
  /** `options` are a server's answer: shown as they came */
  ranked?: boolean;
  /** a server search starts at this many letters */
  minChars?: number;
  loading?: boolean;
  /** no list on this server: the plain id box with a hint */
  unavailable?: boolean;
  unavailableHint?: ReactNode;
  placeholder?: string;
  /** the plain id box's placeholder: what an id looks like here */
  rawPlaceholder?: string;
  /** a raw id as it is stored (an item's "#123" as "123"); null: not an id here, nothing changes */
  normalizeRaw?: (text: string) => string | null;
  renderIcon?: (o: PickOption<T>) => ReactNode;
  /** rows shown at most; default 60 */
  limit?: number;
  disabled?: boolean;
  id?: string;
  "aria-label"?: string;
  className?: string;
  /** starts open / with this text / on this row / as the plain id box (tests, a form that opens on its picker) */
  defaultOpen?: boolean;
  defaultText?: string;
  defaultAt?: number;
  defaultRaw?: boolean;
}

/** A row's facts: words in their tone (never a colour alone). */
export function PickTags({ tags }: { tags?: PickTag[] }) {
  if (!tags?.length) return null;
  return <span className="ka-pick-tags">{tags.map((g, i) => <span key={i} className={`k-badge k-tone-${g.tone ?? "idle"}`} title={g.title}>{g.label}</span>)}</span>;
}

export function EntityPicker<T = unknown>(p: EntityPickerProps<T>) {
  const t = useT();
  const auto = useId();
  const id = p.id ?? auto;
  const listId = `${id}-list`;
  const [raw, setRaw] = useState(!!p.defaultRaw);
  // null: the box is not being edited and shows the stored entry
  const [text, setText] = useState<string | null>(p.defaultText ?? null);
  const [st, setSt] = useState<ListState>({ open: !!p.defaultOpen, at: p.defaultAt ?? -1 });
  // the plain id box's text while it is typed in (null: the stored id)
  const [rawText, setRawText] = useState<string | null>(null);
  const box = useRef<HTMLInputElement>(null);
  const list = useRef<HTMLDivElement>(null);

  const selected = p.selected !== undefined ? p.selected : optionFor(p.options, p.value);
  const query = text ?? "";
  const tooShort = !!p.ranked && query.trim().length < (p.minChars ?? 0);
  const { rows, more } = useMemo(() => {
    const ranked = p.ranked ? [...p.options] : rankOptions(p.options, query);
    const g = groupOptions(ranked, p.limit ?? 60);
    return { rows: g.groups, more: g.more };
  }, [p.options, p.ranked, p.limit, query]);
  const flat = useMemo(() => rows.flatMap((g) => g.options), [rows]);
  const typed = query.trim();
  const exact = !!typed && flat.some((o) => o.id.toLowerCase() === typed.toLowerCase() || fold(o.name) === fold(typed));
  // the raw-id row waits for a server search to answer (else it is the only row for a moment, and a click meant for a
  // hit takes the text instead)
  // a raw id this picker takes (a SteamID64 picker: 17 digits; an item picker: a number)
  const typedRaw = typed ? (p.normalizeRaw ? p.normalizeRaw(typed) : typed) : null;
  const offerTyped = !!typed && !exact && !tooShort && !(p.ranked && p.loading) && typedRaw !== null;
  const count = flat.length + (offerTyped ? 1 : 0);

  // keep the highlighted row in view
  useEffect(() => {
    if (st.open && st.at >= 0) list.current?.querySelector<HTMLElement>(`[id="${id}-opt-${st.at}"]`)?.scrollIntoView?.({ block: "nearest" });
  }, [st, id]);

  const done = () => { setText(null); setSt({ open: false, at: -1 }); p.onQuery?.(""); };
  const pick = (o: PickOption<T>) => { p.onChange(o.id, o); done(); };
  const takeRaw = (s: string) => {
    const v = p.normalizeRaw ? p.normalizeRaw(s) : s.trim();
    // not an id here: the text stays for the admin to finish or fix (Enter used to drop it without a word)
    if (v === null) return;
    if (v !== p.value) p.onChange(v);
    done();
  };
  const leave = () => {
    if (text !== null) {
      const r = pickOnBlur(p.ranked ? flat : p.options, text, p.value);
      if (r.kind === "pick") p.onChange(r.option.id, r.option);
      else if (r.kind === "raw") { const v = p.normalizeRaw ? p.normalizeRaw(r.id) : r.id; if (v !== null && v !== p.value) p.onChange(v); }
      else if (r.kind === "clear") p.onChange("");
    }
    done();
  };
  const key = (e: KeyboardEvent<HTMLInputElement>) => {
    // Enter in a closed box nobody typed in is the form's (it submits, as with any other field)
    if (e.key === "Enter" && !st.open && text === null) return;
    const r = keyStep(st, e.key, count);
    if (r.handled) {
      e.preventDefault();
      if (e.key === "Escape") e.stopPropagation();
    }
    if (r.action === "pick") return st.at < flat.length ? pick(flat[st.at]) : takeRaw(typed);
    if (r.action === "typed") {
      if (text === null) return setSt(r.state);
      // Enter on an exact name or id is that entry; else the text as typed
      const hit = flat.find((o) => o.id.toLowerCase() === typed.toLowerCase()) ?? flat.find((o) => fold(o.name) === fold(typed));
      if (hit) return pick(hit);
      if (!typed) { if (p.value) p.onChange(""); return done(); }
      return takeRaw(typed);
    }
    if (r.action === "revert") return done();
    setSt(r.state);
  };

  // ---- the plain id box: no list on this server, or the advanced mode
  if (p.unavailable || raw) {
    return (
      <div className={cx("ka-picker", p.className)} data-mode="raw">
        <div className="ka-pick-box">
          <TextInput id={id} mono aria-label={p["aria-label"]} value={rawText ?? p.value} placeholder={p.rawPlaceholder ?? p.placeholder} disabled={p.disabled}
            autoComplete="off" spellCheck={false} onBlur={() => setRawText(null)}
            onChange={(e) => { setRawText(e.target.value); const v = p.normalizeRaw ? p.normalizeRaw(e.target.value) : e.target.value.trim(); if ((v ?? "") !== p.value) p.onChange(v ?? ""); }} />
          {p.unavailable ? null : (
            <IconButton size="s" className="ka-pick-mode" label={t("admin.pick.listToggle")} icon={<ListIcon aria-hidden />} disabled={p.disabled}
              onClick={() => { setRaw(false); setText(null); }} />
          )}
        </div>
        {p.unavailable ? <div className="k-hint">{p.unavailableHint ?? t("admin.pick.noCatalog")}</div> : null}
      </div>
    );
  }

  const shown = text ?? selected?.name ?? p.value;
  const unknown = !!p.value && !selected && !p.loading && p.options.length > 0 && !p.ranked;
  let n = 0;
  return (
    <div className={cx("ka-picker", p.className)} data-mode="list">
      <div className="ka-pick-box">
        {selected && p.renderIcon && text === null ? <span className="ka-pick-icon">{p.renderIcon(selected)}</span> : null}
        <TextInput
          ref={box}
          id={id}
          role="combobox"
          aria-label={p["aria-label"]}
          aria-expanded={st.open}
          aria-controls={listId}
          aria-autocomplete="list"
          aria-haspopup="listbox"
          aria-activedescendant={st.open && st.at >= 0 ? `${id}-opt-${st.at}` : undefined}
          data-esc-clears={st.open ? "" : undefined}
          className={cx(text === null && selected?.tone)}
          value={shown}
          placeholder={p.placeholder}
          disabled={p.disabled}
          autoComplete="off"
          spellCheck={false}
          onChange={(e) => { setText(e.target.value); setSt({ open: true, at: -1 }); p.onQuery?.(e.target.value); }}
          onFocus={(e) => e.target.select()}
          onClick={() => setSt((s) => (s.open ? s : { open: true, at: -1 }))}
          onBlur={leave}
          onKeyDown={key}
        />
        <IconButton size="s" className="ka-pick-mode" label={t("admin.pick.rawToggle")} icon={<Hash aria-hidden />} disabled={p.disabled}
          onMouseDown={(e) => e.preventDefault()} onClick={() => { setRaw(true); done(); }} />
      {st.open ? (
        <div ref={list} id={listId} role="listbox" aria-label={p["aria-label"] ?? t("admin.pick.results")} className="ka-suggest ka-pick-list">
          {rows.map((g) => {
            const opts = g.options.map((o) => {
              const i = n++;
              return (
                <button key={`${o.id}\u0000${i}`} id={`${id}-opt-${i}`} type="button" role="option" tabIndex={-1} aria-selected={i === st.at} className={i === st.at ? "sel" : ""}
                  onMouseDown={(e) => { e.preventDefault(); pick(o); }} onMouseEnter={() => setSt((s) => (s.at === i ? s : { ...s, at: i }))}>
                  {p.renderIcon ? <span className="ka-pick-icon">{p.renderIcon(o)}</span> : null}
                  <span className={cx("ka-pick-name", o.tone)}>{o.name}</span>
                  <PickTags tags={o.tags} />
                  <small className="k-mono">{o.sub ?? o.id}</small>
                </button>
              );
            });
            return g.name ? (
              <div key={g.name} role="group" aria-label={g.name} className="ka-pick-group">
                <div className="ka-pick-head" aria-hidden>{g.name}</div>
                {opts}
              </div>
            ) : opts;
          })}
          {offerTyped ? (
            <button id={`${id}-opt-${flat.length}`} type="button" role="option" tabIndex={-1} aria-selected={st.at === flat.length} className={cx("ka-pick-typed", st.at === flat.length && "sel")}
              onMouseDown={(e) => { e.preventDefault(); takeRaw(typed); }}>
              <span>{t("admin.pick.useTyped", { text: typed })}</span>
            </button>
          ) : null}
          {tooShort ? <div className="ka-pick-note">{t("admin.pick.typeMore", { n: p.minChars ?? 0 })}</div>
            : p.loading && !flat.length ? <div className="ka-pick-note">{p.ranked ? t("admin.pick.searching") : t("admin.pick.loading")}</div>
              : !flat.length ? <div className="ka-pick-note">{t("admin.pick.none")}</div>
                : more > 0 ? <div className="ka-pick-note">{t("admin.pick.more", { n: more })}</div> : null}
        </div>
      ) : null}
      </div>
      {p.value && text === null ? (
        <div className="ka-pick-line">
          {selected && (selected.sub ?? selected.id) !== selected.name ? <span className="ka-pick-id k-mono" title={selected.sub ?? selected.id}>{selected.sub ?? selected.id}</span> : null}
          {selected ? <PickTags tags={selected.tags} /> : null}
          {unknown ? <span className="k-hint">{t("admin.pick.notListed")}</span> : null}
        </div>
      ) : null}
    </div>
  );
}
