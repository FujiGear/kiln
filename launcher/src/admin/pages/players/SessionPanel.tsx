// A player's session view on the Players page (KILNWARDEN ONLY, catalog.ts "playerSessions"): the server user group and the
// rights it gives, the Kiln permission groups, the team, the admin powers that are on, and how long they have been on, their
// last seen, time played and joins from the host's own log (AdminHost.usePlayerActivity). Each line is left out when the
// server or the host does not know it.
import { teamColor } from "../../api/protect-admin";
import type { AdminPlayer, AdminPlayerActivity, AdminRight } from "../../../api/admin";
import { useT } from "../../../i18n";
import { userGroupName } from "../../sessions";
import type { PermissionsModel } from "../../types";
import { Badge, KeyValue, dur, agoS, whenS } from "../../ui";

const RIGHT_KEYS: Record<AdminRight, string> = {
  kickBan: "kwDeck.players.rightKickBan", accessInventories: "kwDeck.players.rightAccessInventories", editBase: "kwDeck.players.rightEditBase",
  editWorld: "kwDeck.players.rightEditWorld", extendBase: "kwDeck.players.rightExtendBase",
};
const POWER_KEYS: Record<string, string> = {
  god: "kwDeck.players.powerGod", stamina: "kwDeck.players.powerStamina", mana: "kwDeck.players.powerMana", noFall: "kwDeck.players.powerNoFall", aura: "kwDeck.players.powerAura",
};

export default function SessionPanel({ p, perms, activity }: { p: AdminPlayer; perms: PermissionsModel | undefined; activity: AdminPlayerActivity | undefined }) {
  const t = useT();
  const group = userGroupName(p, perms?.userGroupIds, perms?.serverUserGroups);
  const kilnGroups = p.steamId ? perms?.players?.[p.steamId]?.groups ?? [] : [];
  const powers = Object.entries(p.powers ?? {}).filter(([, on]) => on).map(([k]) => k);
  const iso = (s: string | null | undefined) => (s ? Math.floor(Date.parse(s) / 1000) : 0);
  const groupLine = p.userGroupId !== undefined ? (group ? t("kwDeck.players.groupNamed", { name: group, id: p.userGroupId }) : t("kwDeck.players.groupId", { id: p.userGroupId })) : null;
  const rows = [
    groupLine ? [t("kwDeck.players.group"), groupLine] : null,
    p.rights ? [t("kwDeck.players.rights"), p.rights.length ? <span className="ka-inline">{p.rights.map((r) => <Badge key={r} tone="info">{t(RIGHT_KEYS[r] ?? r)}</Badge>)}</span> : <span className="k-muted">{t("kwDeck.players.rightsNone")}</span>] : null,
    kilnGroups.length ? [t("kwDeck.players.kilnGroups"), <span key="kg" className="ka-inline">{kilnGroups.map((g) => <Badge key={g} tone="idle">{g}</Badge>)}</span>] : null,
    p.team ? [t("kwDeck.players.team"), <span key="team" className="ka-inline"><span className="ka-team-dot" style={{ backgroundColor: teamColor(p.team.color) ?? undefined }} aria-hidden />{p.team.name}{p.team.leader ? <Badge tone="ember">{t("kwDeck.players.leader")}</Badge> : null}</span>] : null,
    powers.length ? [t("kwDeck.players.powers"), <span key="pw" className="ka-inline">{powers.map((k) => <Badge key={k} tone="ember">{t(POWER_KEYS[k] ?? k)}</Badge>)}</span>] : null,
    activity?.sessionSeconds != null ? [t("kwDeck.players.onFor"), dur(activity.sessionSeconds)] : null,
    activity && !activity.online && iso(activity.lastSeen) ? [t("kwDeck.players.lastSeen"), <span key="ls" title={whenS(iso(activity.lastSeen))}>{agoS(iso(activity.lastSeen))}</span>] : null,
    activity ? [t("kwDeck.players.played", { days: activity.playedDays }), dur(activity.playedSeconds)] : null,
    activity ? [t("kwDeck.players.joins"), String(activity.joins)] : null,
    activity && iso(activity.firstSeen) ? [t("kwDeck.players.firstSeen"), <span key="fs" title={whenS(iso(activity.firstSeen))}>{agoS(iso(activity.firstSeen))}</span>] : null,
  ] as Parameters<typeof KeyValue>[0]["rows"];
  if (!rows.some(Boolean)) return null;
  return (
    <div className="ka-tool" data-testid="player-session">
      <span className="k-label">{t("kwDeck.players.session")}</span>
      <KeyValue rows={rows} />
    </div>
  );
}
