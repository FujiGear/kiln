// The zone presets (KILNWARDEN ONLY; 0.2.0-dev.32.1, AlphaNovaLight): two big tiles, "PvP zone" (players may
// fight each other here, nothing else changes) and "Safe zone" (no PvP; heals the players inside and keeps enemies off
// them, each by a switch on the tile, where the server lists the effect in gameplay_status.zoneEffects), and the way to
// the full form: a third tile ("Custom", the Zones page) or a small link under them ("Advanced…", the map's form).
// The PvP tile says how the server's PvP mode (pvp_get) bears on the zone: with PvP off it offers "Allow PvP in PvP
// zones" (pvp_set {mode: "arenas"} after the Teams page's "Turn PvP on?"; a sensitive op: Kilnwarden asks for the
// password again), or says who can where the session may not; with PvP everywhere it says the zone matters only in "PvP
// zones only".
// Mounted by the Zones page and the map's zone form only where useProtectFeatures() says so: never in the Kiln Launcher.
import { Check, ShieldCheck, SlidersHorizontal, Swords } from "lucide-react";
import { useRef, type KeyboardEvent, type ReactNode } from "react";
import { useAdminCall, useAdminQuery } from "../../../api/admin";
import { useT } from "../../../i18n";
import type { PvpState } from "../../api/protect-admin";
import { useHostOp } from "../../catalog";
import type { GameplayStatus } from "../../types";
import { Button, Toggle, confirm, cx, toastError, toastOk } from "../../ui";
import { SAFE_HEAL, type ZoneKind } from "../../zones";

/** The zone effects this server has (gameplay_status.zoneEffects), and why calm does nothing on it now, if so. */
export interface ZoneEffects {
  heal: boolean;
  calm: boolean;
  /** as zoneArgs takes them */
  list: string[];
  /** calm zones do not work here now: the server's reason ("" when it gives none); null: they work */
  calmOff: string | null;
}

/** What gameplay_status says of the zone effects (none on a Kiln.Admin older than 0.2.0-dev.32.1). */
export function zoneEffectsOf(g: GameplayStatus | null | undefined): ZoneEffects {
  const list = (g?.zoneEffects ?? []).filter((e) => e === "heal" || e === "calm");
  const calm = list.includes("calm");
  return { heal: list.includes("heal"), calm, list, calmOff: calm && g?.calmActive === false ? g.calmReason ?? "" : null };
}

/** The server's zone effects, read while a zone form is open (the Zones page reads gameplay_status anyway). */
export function useZoneEffects(): ZoneEffects {
  const g = useAdminQuery<GameplayStatus>("gameplay_status", {}, { refetchInterval: 10_000 });
  return zoneEffectsOf(g.data);
}

/** The safe zone's two switches. */
export interface ZoneFx { heal: boolean; calm: boolean }
/** How a NEW safe zone's switches start: enemies kept off, healing off until it is switched on (AlphaNovaLight asked for
 *  healing to be opt-in). A zone being changed starts from its own values instead. */
export const SAFE_FX_NEW: ZoneFx = { heal: false, calm: true };

const ORDER: ZoneKind[] = ["pvp", "safe", "custom"];

export function ZoneKindTiles({ value, onChange, fx, onFx, healRate = SAFE_HEAL, effects, last }: {
  /** null: nothing picked yet */
  value: ZoneKind | null;
  onChange: (kind: ZoneKind) => void;
  fx: ZoneFx;
  onFx: (fx: ZoneFx) => void;
  /** what the heal switch gives: percent of a player's health every 2 s (a changed zone's own rate) */
  healRate?: number;
  effects: ZoneEffects;
  /** the full form: a third tile ("Custom") or a small link under the tiles ("Advanced…") */
  last: "tile" | "link";
}) {
  const t = useT();
  const box = useRef<HTMLDivElement>(null);
  const at = value ? ORDER.indexOf(value) : -1;
  // a radio group: the arrows move the choice, as in the segmented controls
  const key = (e: KeyboardEvent) => {
    if ((e.target as HTMLElement).getAttribute("role") !== "radio") return;
    const step = e.key === "ArrowRight" || e.key === "ArrowDown" ? 1 : e.key === "ArrowLeft" || e.key === "ArrowUp" ? -1 : 0;
    if (!step) return;
    e.preventDefault();
    const next = ORDER[at < 0 ? (step > 0 ? 0 : ORDER.length - 1) : (at + step + ORDER.length) % ORDER.length];
    onChange(next);
    requestAnimationFrame(() => box.current?.querySelector<HTMLElement>(`[data-kind="${next}"]`)?.focus());
  };
  const radio = (kind: ZoneKind, i: number) => ({
    type: "button" as const, role: "radio", "aria-checked": value === kind, "data-kind": kind, tabIndex: (at < 0 ? i === 0 : value === kind) ? 0 : -1,
    "data-testid": `zone-kind-${kind === "custom" ? "advanced" : kind}`, onClick: () => onChange(kind),
  });
  // the tile says what the zone will do: an effect counts only where the server lists it and its switch is on
  const heals = effects.heal && fx.heal, calms = effects.calm && fx.calm;
  const safeText = heals && calms ? t("admin.zones.kind.safeBoth") : heals ? t("admin.zones.kind.safeHeal") : calms ? t("admin.zones.kind.safeCalm") : t("admin.zones.kind.safePlain");
  const tile = (kind: ZoneKind, i: number, icon: ReactNode, title: string, text: string, more?: ReactNode) => (
    <div className={cx("ka-zkind", `ka-zkind-${kind}`, value === kind && "on")} style={{ animationDelay: `${i * 45}ms` }}>
      <button className="ka-zkind-head" {...radio(kind, i)}>
        <span className="ka-zkind-icon" aria-hidden>{icon}</span>
        <span className="ka-zkind-text"><b>{title}</b><small>{text}</small></span>
        <span className="ka-zkind-mark" aria-hidden>{value === kind ? <Check /> : null}</span>
      </button>
      {value === kind && more ? <div className="ka-zkind-more">{more}</div> : null}
    </div>
  );
  const safeMore = effects.heal || effects.calm ? (
    <>
      {effects.heal ? <span className="ka-zkind-fx" data-testid="zone-safe-heal"><Toggle checked={fx.heal} onChange={(heal) => onFx({ ...fx, heal })} label={t("admin.zones.fx.heal")} hint={t("admin.zones.fx.healHint", { n: healRate })} /></span> : null}
      {effects.calm ? <span className="ka-zkind-fx" data-testid="zone-safe-calm"><Toggle checked={fx.calm} onChange={(calm) => onFx({ ...fx, calm })} label={t("admin.zones.fx.calm")} hint={t("admin.zones.fx.calmHint")} /></span> : null}
      {effects.calmOff !== null && fx.calm ? <p className="ka-zkind-note warn" data-testid="zone-calm-note">{effects.calmOff ? t("admin.zones.fx.calmOffWhy", { reason: effects.calmOff }) : t("admin.zones.fx.calmOff")}</p> : null}
    </>
  ) : null;
  return (
    <div ref={box} className="ka-zkinds" role="radiogroup" aria-label={t("admin.zones.kind.label")} onKeyDown={key}>
      {tile("pvp", 0, <Swords />, t("admin.zones.pvp.arena"), t("admin.zones.kind.pvpText"), <PvpModeNote />)}
      {tile("safe", 1, <ShieldCheck />, t("admin.zones.pvp.safe"), safeText, safeMore)}
      {last === "tile"
        ? tile("custom", 2, <SlidersHorizontal />, t("admin.zones.kind.custom"), t("admin.zones.kind.customText"))
        : <button className={cx("ka-zkind-link", value === "custom" && "on")} {...radio("custom", 2)}><SlidersHorizontal aria-hidden />{t("admin.zones.kind.advanced")}</button>}
    </div>
  );
}

/** How the server's PvP mode bears on a PvP zone; nothing when PvP is set to PvP zones only (the zone then does what its
 *  tile says), while the mode is not read yet, and where the session does not list pvp_get. */
function PvpModeNote() {
  const t = useT();
  const has = useHostOp("pvp_get");
  // a moderator's session lists pvp_get, not pvp_set (Kilnwarden's KapPolicy): the note then says who can
  const canSet = useHostOp("pvp_set");
  const pvp = useAdminQuery<PvpState>("pvp_get", {}, { enabled: has, refetchInterval: 10_000 });
  const allow = useAdminCall<PvpState>("pvp_set", { invalidates: ["pvp_get"], onSuccess: () => toastOk(t("admin.zones.pvpNote.allowed")), onError: (e) => toastError(e) });
  // PvP goes on for the whole server (every PvP zone, not only this one): the Teams page's question first, as there
  const allowArenas = async () => {
    const mode = t("admin.teams.mode.arenas");
    if (!(await confirm({ title: t("admin.teams.pvpOnTitle", { mode }), body: <p>{t("admin.teams.pvpOnBody")}</p>, ok: t("admin.teams.turnOn") }))) return;
    allow.mutate({ mode: "arenas" });
  };
  const s = pvp.data;
  if (!has || !s) return null;
  if (!s.available) return <p className="ka-zkind-note warn" data-testid="zone-pvp-mode-note" data-mode="unavailable">{s.reason ? t("admin.zones.pvpNote.unavailable", { reason: s.reason }) : t("admin.teams.pvpUnavailable")}</p>;
  if (s.mode === "off")
    return (
      <div className="ka-zkind-note warn" data-testid="zone-pvp-mode-note" data-mode="off">
        <span>{canSet ? t("admin.zones.pvpNote.off") : t("admin.zones.pvpNote.offAsk", { page: t("admin.pages.teams") })}</span>
        {canSet ? <Button size="s" variant="secondary" loading={allow.isPending} onClick={() => void allowArenas()}>{t("admin.zones.pvpNote.allow")}</Button> : null}
      </div>
    );
  if (s.mode === "everywhere") return <p className="ka-zkind-note" data-testid="zone-pvp-mode-note" data-mode="everywhere">{t("admin.zones.pvpNote.everywhere", { mode: t("admin.teams.mode.arenas") })}</p>;
  return null;
}
