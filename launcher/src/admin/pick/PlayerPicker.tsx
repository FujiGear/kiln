// The player picker: a player by SteamID64, from everyone the server knows (who is in the world now, who the admin
// pages have seen on it, who the permissions file names), found by name, instead of a box that wants 17 digits. A
// SteamID64 typed or pasted as it is still works (somebody who has never been on the server).
import { useMemo } from "react";
import { useAdminQuery, useAdminState } from "../../api/admin";
import { t as tr, useT } from "../../i18n";
import { useServerId } from "../common";
import { knownPlayers, useHistory } from "../history";
import type { PermissionsModel } from "../types";
import { Avatar } from "../ui";
import { EntityPicker } from "./EntityPicker";
import type { PickOption } from "./logic";

export interface KnownPlayer {
  steamId: string;
  name?: string | null;
  online?: boolean;
  /** unix seconds */
  lastSeen?: number;
}

/** The players as the picker lists them: in the world first, then seen before, each by name; without `exclude`. */
export function playerOptions(players: readonly KnownPlayer[], exclude: readonly string[] = []): PickOption<KnownPlayer>[] {
  const by = new Map<string, KnownPlayer>();
  for (const p of players) {
    if (!/^\d{17}$/.test(p.steamId) || exclude.includes(p.steamId)) continue;
    const had = by.get(p.steamId);
    // one row per player: online wins, a name wins over none
    if (!had || (p.online && !had.online)) by.set(p.steamId, { ...had, ...p, name: p.name || had?.name });
    else if (!had.name && p.name) by.set(p.steamId, { ...had, name: p.name });
  }
  const list = [...by.values()];
  // a name nobody has ("Unknown") or that two players share: the last digits of the SteamID tell those rows apart, as
  // a fact under the name ("…0777"); the whole SteamID is only the row's hover title
  const uses = new Map<string, number>();
  for (const p of list) if (p.name) uses.set(p.name, (uses.get(p.name) ?? 0) + 1);
  return list
    .sort((a, b) => Number(!!b.online) - Number(!!a.online) || Number(!a.name) - Number(!b.name) || (a.name ?? "").localeCompare(b.name ?? "") || a.steamId.localeCompare(b.steamId))
    .map((p) => ({
      id: p.steamId, name: p.name || tr("admin.players.unknown"), ref: p.steamId,
      sub: !p.name || (uses.get(p.name) ?? 0) > 1 ? `…${p.steamId.slice(-4)}` : undefined,
      tags: p.online ? [{ label: tr("admin.pick.player.online"), tone: "ok" }] : [],
      group: p.online ? tr("admin.pick.player.inWorld") : tr("admin.pick.player.seen"), data: p,
    }));
}

/** A player's picture: their initials, with the dot of somebody in the world. */
const icon = (o: PickOption<KnownPlayer>) => <Avatar name={o.name} online={!!o.data?.online} />;

/** A SteamID64 as somebody pastes it; null for anything else. */
export const rawSteamId = (text: string): string | null => (/^\d{17}$/.test(text.trim()) ? text.trim() : null);

/** Everyone this server knows by SteamID: the players in the world, the admin pages' history, the permissions file. */
export function useKnownPlayers(): KnownPlayer[] {
  const id = useServerId();
  const st = useAdminState();
  const hist = useHistory(id);
  const perms = useAdminQuery<PermissionsModel>("permissions_get", {}, { staleTime: 30_000 });
  return useMemo(() => [
    ...(st.state?.players ?? []).filter((p) => p.steamId).map((p) => ({ steamId: p.steamId!, name: p.name, online: true })),
    ...knownPlayers(hist, perms.data?.players ?? {}),
  ], [st.state?.players, hist, perms.data]);
}

/** The picker over players somebody else gathered. */
export function SteamIdPickerView({ players, exclude, value, onChange, placeholder, ...rest }: {
  players: readonly KnownPlayer[]; exclude?: readonly string[]; value: string; onChange: (steamId: string, player?: KnownPlayer) => void; placeholder?: string; id?: string; "aria-label"?: string; disabled?: boolean;
}) {
  const t = useT();
  const options = useMemo(() => playerOptions(players, exclude), [players, exclude, t]); // eslint-disable-line react-hooks/exhaustive-deps
  return (
    <EntityPicker<KnownPlayer>
      {...rest}
      value={value}
      onChange={(sid, o) => onChange(sid, o?.data)}
      options={options}
      normalizeRaw={rawSteamId}
      renderIcon={icon}
      emptyHint={t("admin.pick.player.emptyHint")}
      placeholder={placeholder ?? t("admin.pick.player.placeholder")}
      rawPlaceholder={t("admin.pick.player.raw")}
    />
  );
}

/** A player by SteamID64. With `value=""` and an `onChange` that adds, it is an "add a player" box. */
export function SteamIdPicker(p: { exclude?: readonly string[]; value: string; onChange: (steamId: string, player?: KnownPlayer) => void; placeholder?: string; id?: string; "aria-label"?: string; disabled?: boolean }) {
  const players = useKnownPlayers();
  return <SteamIdPickerView {...p} players={players} />;
}
