// Pickers over a set the page already has, where a native <select> stood: a team (with its colour), a base, a player
// in the world. The same searchable list as the other pickers (./EntityPicker.tsx), closed: the list is all there is,
// so there is no raw id and no "#" button.
import { useMemo } from "react";
import type { AdminPlayer } from "../../api/admin";
import { useT } from "../../i18n";
import { playerName } from "../common";
import { teamColor } from "../api/protect-admin";
import { Avatar } from "../ui";
import { EntityPicker } from "./EntityPicker";
import { Tile } from "./icons";
import type { PickOption } from "./logic";

/** The id that stands for "none of them" in a picker whose value may be empty (never an id of the set). */
const NONE = "—";

export interface TeamLike {
  id: string;
  name: string;
  color?: string | null;
  members?: readonly unknown[];
}

/** A team by its id, each with its colour; `none`: the words for "no team" (the first row, and what an empty value
 *  shows). */
export function TeamPicker({ teams, value, onChange, none, id, "aria-label": aria, disabled }: {
  teams: readonly TeamLike[]; value: string | null; onChange: (team: string | null) => void; none: string; id?: string; "aria-label"?: string; disabled?: boolean;
}) {
  const t = useT();
  const options = useMemo<PickOption<TeamLike | null>[]>(() => [
    { id: NONE, name: none, ref: "", data: null },
    ...teams.map((x) => ({ id: x.id, name: x.name, sub: x.members ? t("admin.pick.team.members", { n: x.members.length }) : undefined, data: x })),
  ], [teams, none, t]);
  return (
    <EntityPicker<TeamLike | null>
      id={id}
      aria-label={aria}
      closed
      disabled={disabled}
      value={value ?? NONE}
      options={options}
      onChange={(v) => onChange(!v || v === NONE ? null : v)}
      placeholder={none}
      renderIcon={(o) => (o.data ? <span className="ka-tile ka-team-tile" style={{ backgroundColor: teamColor(o.data.color) ?? undefined }} aria-hidden /> : <Tile size={30} kind="villager" />)}
    />
  );
}

/** One of a few named things by id (a base, a group): `none` as TeamPicker's. */
export function NamedPicker({ options, value, onChange, none, kind, id, "aria-label": aria, disabled }: {
  options: readonly { id: string; name: string; sub?: string; ref?: string }[]; value: string | null; onChange: (id: string | null) => void; none: string; kind?: string; id?: string; "aria-label"?: string; disabled?: boolean;
}) {
  const rows = useMemo<PickOption[]>(() => [{ id: NONE, name: none, ref: "" }, ...options.map((o) => ({ id: o.id, name: o.name, sub: o.sub, ref: o.ref }))], [options, none]);
  return (
    <EntityPicker
      id={id}
      aria-label={aria}
      closed
      disabled={disabled}
      value={value ?? NONE}
      options={rows}
      onChange={(v) => onChange(!v || v === NONE ? null : v)}
      placeholder={none}
      renderIcon={kind ? (o) => <Tile size={30} kind={o.id === NONE ? "item" : kind} /> : undefined}
    />
  );
}

/** "Where somebody stands": the players in the world as buttons, one click each (their initials, their name); with
 *  more of them than fit a row or two, a picker over them instead. */
export function PlayerHere({ players, onPick, label, caption, max = 6 }: { players: readonly AdminPlayer[]; onPick: (p: AdminPlayer) => void; label: (name: string) => string; /** words before the buttons */ caption?: string; max?: number }) {
  const t = useT();
  const options = useMemo<PickOption<AdminPlayer>[]>(() => players.map((p) => ({ id: String(p.entity), name: playerName(p), ref: p.steamId ?? "", data: p })), [players]);
  if (!players.length) return null;
  if (players.length > max)
    return (
      <EntityPicker<AdminPlayer> aria-label={t("admin.pick.player.here")} closed value="" options={options} placeholder={t("admin.pick.player.here")}
        onChange={(_, o) => { if (o?.data) onPick(o.data); }} renderIcon={(o) => <Avatar name={o.name} online />} />
    );
  return (
    <div className="ka-who" role="group" aria-label={t("admin.pick.player.here")}>
      {caption ? <span className="k-hint ka-who-caption">{caption}</span> : null}
      {players.map((p) => (
        <button key={p.entity} type="button" className="ka-who-btn" title={label(playerName(p))} aria-label={label(playerName(p))} onClick={() => onPick(p)}>
          <Avatar name={playerName(p)} online /><span>{playerName(p)}</span>
        </button>
      ))}
    </div>
  );
}
