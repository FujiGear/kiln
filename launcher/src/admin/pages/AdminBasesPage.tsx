// /admin/bases (KILNWARDEN ONLY: owner 2026-11-29; never listed by the Kiln Launcher, see api/protect-admin.ts):
// every base with its Flame Altars, owner (a team or players), founder and protection; locked single objects (chests,
// doors, any prop) and chest labels. Kiln.Admin's bases_*, objects_* and chest_label ops. A base is protected only when
// an admin turns it on here (owner 2026-11-29).
import { useState } from "react";
import { useAdminCall, useAdminQuery } from "../../api/admin";
import { t as tr, useT } from "../../i18n";
import { CoordInputs, NeedsOp, coordText, parseCoords, playerName, steamIdError, usePlayers, withAdmin, type CoordText } from "../common";
import { useHostOp } from "../catalog";
import { OfflineNote } from "../ConnectionBar";
import { Badge, Banner, Button, Card, EmptyState, Field, NumberInput, Page, PageHeader, Select, Table, TextInput, Toggle, confirm, fmtAgo, fmtPos, toastError, toastOk } from "../ui";
import { SteamIdPicker } from "../pick/PlayerPicker";
import {
  BASE_DEFAULT_KINDS, BASE_KINDS, LIMITS, OBJECT_DEFAULT_DENY, OBJECT_DENY, nameOf, objectProblem, parseSlots, slotsText,
  type Base, type BaseProtect, type Kind, type LockedObject, type ObjectDeny, type ObjectProtectArgs, type Problem, type Team,
} from "../api/protect-admin";

const kindLabel = (k: Kind) => tr(`admin.bases.kind.${k === "other" ? "misc" : k}`);
const denyLabel = (d: ObjectDeny) => tr(`admin.bases.deny.${d}`);

function problemText(p: Problem): string | null {
  if (!p) return null;
  switch (p.field) {
    case "deny": return tr("admin.bases.pickDeny");
    case "owners": return tr("admin.bases.teamOrPlayers");
    case "players": return tr("admin.common.steamIdFormat");
    case "slots": return tr("admin.bases.slotsRule");
    case "label": return tr("admin.bases.labelRule", { max: p.max ?? LIMITS.labelMax });
    default: return p.field;
  }
}

/** Who a base or a lock belongs to, in one line. */
function ownerText(team: string | null, players: string[], teams: Team[], names: Map<string, string>): string {
  if (team) return tr("admin.bases.teamOwner", { name: teams.find((x) => x.id === team)?.name ?? team });
  if (players.length) return players.map((p) => nameOf(p, teams, names)).join(", ");
  return tr("admin.bases.noOwner");
}

function useNames() {
  const players = usePlayers();
  const names = new Map<string, string>();
  for (const p of players) if (p.steamId) names.set(p.steamId, playerName(p));
  return names;
}

function BasesPage() {
  const t = useT();
  const bases = useAdminQuery<Base[]>("bases_list", {}, { refetchInterval: 10_000 });
  const teams = useAdminQuery<Team[]>("teams_list", {}, { staleTime: 10_000 });
  const objects = useAdminQuery<LockedObject[]>("objects_list", {}, { refetchInterval: 10_000, enabled: useHostOp("objects_list") });
  // a moderator's session lists bases_list and objects_list only: the page is then read-only (Kilnwarden's KapPolicy)
  const canSet = useHostOp("bases_set");
  const canLock = useHostOp("objects_protect");
  const [editing, setEditing] = useState<Base | null>(null);
  const [locking, setLocking] = useState<LockedObject | "new" | null>(null);
  const list = bases.data ?? [];
  const tl = teams.data ?? [];
  return (
    <Page>
      <PageHeader title={t("admin.bases.title")} sub={t("admin.bases.sub", { n: list.filter((b) => b.present).length, on: list.filter((b) => b.protect.on).length })} />
      <OfflineNote />
      <NeedsOp ops={["bases_list"]} what={t("admin.bases.title")}>
        {!canSet && !canLock ? <p className="k-hint">{t("kwDeck.readOnly")}</p> : null}
        <div className="ka-split">
          <div className="k-stack" style={{ gap: 22, minWidth: 0 }}>
            <BaseList bases={list} teams={tl} error={bases.error?.message} onEdit={setEditing} />
            {objects.data ? <ObjectList objects={objects.data} teams={tl} onEdit={setLocking} /> : null}
          </div>
          <div className="k-stack" style={{ gap: 22, minWidth: 0 }}>
            {editing && canSet ? <BaseForm key={editing.key} base={editing} teams={tl} onDone={() => setEditing(null)} /> : null}
            {locking && canLock ? <LockObjectCard key={locking === "new" ? "new" : locking.id} lock={locking === "new" ? null : locking} teams={tl} onDone={() => setLocking(null)} /> : null}
            <ChestLabelCard />
            <p className="k-hint">{t("admin.bases.footHint")}</p>
          </div>
        </div>
      </NeedsOp>
    </Page>
  );
}

function BaseList({ bases, teams, error, onEdit }: { bases: Base[]; teams: Team[]; error?: string; onEdit: (b: Base) => void }) {
  const t = useT();
  const names = useNames();
  const canSet = useHostOp("bases_set");
  return (
    <Card title={t("admin.bases.listTitle")} sub={t("admin.bases.listSub")}>
      {error ? <div className="k-error-text">{error}</div> : null}
      <Table aria-label={t("admin.bases.listTitle")} rows={bases} rowKey={(b) => b.key} maxHeight={480}
        empty={<EmptyState title={t("admin.bases.noneTitle")} hint={t("admin.bases.noneHint")} />}
        columns={[
          { key: "n", header: t("admin.bases.name"), render: (b) => <span><b>{b.name || t("admin.bases.unnamed")}</b> <span className="k-hint">{t("admin.bases.altars", { n: b.altars.length })}</span>{b.present ? null : <Badge tone="warn">{t("admin.bases.gone")}</Badge>}</span>, sort: (a, b) => (a.name ?? "").localeCompare(b.name ?? "") },
          { key: "w", header: t("admin.bases.where"), width: "150px", render: (b) => (b.min && b.max ? <span className="k-mono">{fmtPos({ x: (b.min.x + b.max.x) / 2, y: (b.min.y + b.max.y) / 2, z: (b.min.z + b.max.z) / 2 })}</span> : "-") },
          { key: "o", header: t("admin.bases.owner"), render: (b) => ownerText(b.team, b.players, teams, names) },
          { key: "f", header: t("admin.bases.founder"), width: "130px", render: (b) => (b.founder ? nameOf(b.founder, teams, names) : <span className="k-muted">{t("admin.bases.unknown")}</span>) },
          { key: "p", header: t("admin.bases.protection"), width: "120px", render: (b) => (b.protect.on ? <Badge tone={b.zone?.active === false ? "warn" : "ok"}>{t("admin.bases.protected")}</Badge> : <Badge>{t("admin.bases.open")}</Badge>) },
          ...(canSet ? [{ key: "x", header: "", width: "80px", render: (b: Base) => <Button size="s" variant="ghost" onClick={() => onEdit(b)}>{t("admin.bases.edit")}</Button> }] : []),
        ]} />
    </Card>
  );
}

function BaseForm({ base, teams, onDone }: { base: Base; teams: Team[]; onDone: () => void }) {
  const t = useT();
  const names = useNames();
  const [team, setTeam] = useState<string | null>(base.team);
  const [players, setPlayers] = useState<string[]>(base.players);
  const [founder, setFounder] = useState(base.founder ?? "");
  const [p, setP] = useState<BaseProtect>(() => (base.protect.on ? base.protect : { ...base.protect, kinds: base.protect.kinds.length ? base.protect.kinds : [...BASE_DEFAULT_KINDS] }));
  const save = useAdminCall<Base[]>("bases_set", { invalidates: ["bases_list", "zones_list"], onSuccess: () => { toastOk(t("admin.bases.saved", { name: base.name || base.key })); onDone(); }, onError: (e) => toastError(e) });
  const up = (o: Partial<BaseProtect>) => setP((x) => ({ ...x, ...o }));
  const submit = async () => {
    if (founder && steamIdError(founder, true)) return toastError({ message: steamIdError(founder, true) });
    if (p.on && !team && !players.length && !(await confirm({ title: t("admin.bases.noOwnerTitle"), body: <p>{p.allowAdmins ? t("admin.bases.noOwnerAdmins") : t("admin.bases.noOwnerBody")}</p>, ok: t("admin.bases.protectAnyway") }))) return;
    save.mutate({ altar: base.key, team, players: team ? [] : players, protect: p, ...(founder !== (base.founder ?? "") ? { founder } : {}) } as unknown as Record<string, never>);
  };
  return (
    <Card title={t("admin.bases.editTitle", { name: base.name || t("admin.bases.unnamed") })} sub={t("admin.bases.formSub")}>
      <div className="k-stack">
        <Field label={t("admin.bases.ownerTeam")}>
          <Select aria-label={t("admin.bases.ownerTeam")} value={team ?? ""} onChange={(v) => setTeam(v || null)} options={[{ value: "", label: t("admin.bases.noTeam") }, ...teams.map((x) => ({ value: x.id, label: x.name }))]} />
        </Field>
        {!team ? (
          <Field label={t("admin.bases.ownerPlayers")}>
            <div className="k-stack" style={{ gap: 4 }}>
              {players.map((s) => <div key={s} className="ka-inline"><span>{nameOf(s, teams, names)} <span className="k-hint k-mono">{s}</span></span><Button size="s" variant="ghost" onClick={() => setPlayers(players.filter((x) => x !== s))}>{t("common.remove")}</Button></div>)}
              <SteamIdPicker aria-label={t("admin.bases.addPlayer")} placeholder={t("admin.pick.player.add")} value="" exclude={players}
                onChange={(sid) => {
                  if (!sid) return;
                  const err = steamIdError(sid, true);
                  if (err) return toastError({ message: err });
                  if (!players.includes(sid)) setPlayers([...players, sid]);
                }} />
            </div>
          </Field>
        ) : null}
        <Field label={t("admin.bases.founder")} hint={t("admin.bases.founderHint")}><SteamIdPicker aria-label={t("admin.bases.founder")} value={founder} onChange={setFounder} /></Field>
        <Toggle label={t("admin.bases.protectOn")} checked={p.on} onChange={(on) => up({ on })} />
        {p.on ? (
          <>
            <Toggle label={t("admin.bases.buildMembers")} checked={p.build} onChange={(build) => up({ build })} />
            <Field label={t("admin.bases.private")} hint={t("admin.bases.privateHint")}>
              <div className="ka-flags">
                {BASE_KINDS.map((k) => (
                  <label key={k}><input type="checkbox" checked={p.kinds.includes(k)} onChange={(e) => up({ kinds: e.target.checked ? [...p.kinds, k] : p.kinds.filter((x) => x !== k) })} /> {kindLabel(k)}</label>
                ))}
              </div>
            </Field>
            <Toggle label={t("admin.bases.transfer")} checked={p.transfer} onChange={(transfer) => up({ transfer })} />
            <Toggle label={t("admin.bases.altarActions")} checked={p.altar} onChange={(altar) => up({ altar })} />
            <Toggle label={t("admin.bases.adminsToo")} checked={p.allowAdmins} onChange={(allowAdmins) => up({ allowAdmins })} />
            <p className="k-hint">{t("admin.bases.stockHint")}</p>
            <p className="k-hint">{t("admin.bases.buildFreeHint")}</p>
          </>
        ) : <p className="k-hint">{t("admin.bases.offHint")}</p>}
        <div className="ka-inline">
          <Button loading={save.isPending} onClick={submit}>{t("common.save")}</Button>
          <Button variant="ghost" onClick={onDone}>{t("common.cancel")}</Button>
        </div>
      </div>
    </Card>
  );
}

function ObjectList({ objects, teams, onEdit }: { objects: LockedObject[]; teams: Team[]; onEdit: (o: LockedObject | "new") => void }) {
  const t = useT();
  const names = useNames();
  const canLock = useHostOp("objects_protect");
  const canUnlock = useHostOp("objects_remove");
  const remove = useAdminCall<LockedObject[]>("objects_remove", { invalidates: ["objects_list"], onSuccess: () => toastOk(t("admin.bases.unlocked")), onError: (e) => toastError(e) });
  return (
    <Card title={t("admin.bases.locksTitle")} sub={t("admin.bases.locksSub", { n: objects.length, max: LIMITS.objects })} actions={canLock ? <Button size="s" disabled={objects.length >= LIMITS.objects} onClick={() => onEdit("new")}>{t("admin.bases.lockNew")}</Button> : null}>
      <Table aria-label={t("admin.bases.locksTitle")} rows={objects} rowKey={(o) => o.id} maxHeight={420}
        empty={<EmptyState title={t("admin.bases.noLocks")} hint={t("admin.bases.noLocksHint")} />}
        columns={[
          { key: "n", header: t("admin.bases.object"), render: (o) => <span><b>{o.label || o.templateName || o.template}</b> {o.label && o.templateName ? <span className="k-hint">{o.templateName}</span> : null}</span> },
          { key: "p", header: t("admin.bases.where"), width: "150px", render: (o) => <span className="k-mono">{fmtPos(o.pos)}</span> },
          { key: "o", header: t("admin.bases.owner"), render: (o) => ownerText(o.team, o.players, teams, names) },
          { key: "d", header: t("admin.bases.refuses"), render: (o) => <span className="k-muted" style={{ fontSize: 15 }}>{o.deny.map(denyLabel).join(", ")}{o.slots ? ` (${t("admin.bases.slotsShort", { list: slotsText(o.slots) })})` : ""}</span> },
          { key: "s", header: t("admin.bases.state"), width: "130px", render: (o) => (o.entity != null ? <Badge tone="ok">{t("admin.bases.locked")}</Badge> : <Badge tone="warn" title={o.missingSince ? fmtAgo(o.missingSince) : undefined}>{t("admin.bases.missing")}</Badge>) },
          ...(canLock || canUnlock ? [{
            key: "x", header: "", width: "150px", render: (o: LockedObject) => (
              <span className="ka-inline" style={{ gap: 4 }}>
                {canLock ? <Button size="s" variant="ghost" onClick={() => onEdit(o)}>{t("admin.bases.edit")}</Button> : null}
                {canUnlock ? <Button size="s" variant="ghost" onClick={async () => {
                  if (await confirm({ title: t("admin.bases.unlockTitle", { name: o.label || o.templateName || o.id }), body: <p>{t("admin.bases.unlockBody")}</p>, ok: t("admin.bases.unlock") })) remove.mutate({ id: o.id });
                }}>{t("admin.bases.unlock")}</Button> : null}
              </span>
            ),
          }] : []),
        ]} />
    </Card>
  );
}

/** Lock a chest or any prop. Kilnwarden's host may mount this on the world chests view and the map with an entity filled in. */
export function LockObjectCard({ lock, teams, entity, onDone }: { lock: LockedObject | null; teams: Team[]; entity?: number; onDone?: () => void }) {
  const t = useT();
  const [byEntity, setByEntity] = useState(lock ? lock.entity != null : true);
  const [ent, setEnt] = useState<number | null>(lock?.entity ?? entity ?? null);
  const [tmpl, setTmpl] = useState(lock?.template ?? "");
  // an existing lock's spot exactly as it is kept (the object is found by it)
  const [pos, setPos] = useState<CoordText>(lock ? { x: String(lock.pos.x), y: String(lock.pos.y), z: String(lock.pos.z) } : coordText(null));
  const [deny, setDeny] = useState<ObjectDeny[]>(lock?.deny ?? [...OBJECT_DEFAULT_DENY]);
  const [team, setTeam] = useState<string | null>(lock?.team ?? null);
  const [players, setPlayers] = useState<string[]>(lock?.players ?? []);
  const names = useNames();
  const [slots, setSlots] = useState(slotsText(lock?.slots));
  const [label, setLabel] = useState(lock?.label ?? "");
  const [admins, setAdmins] = useState(lock?.allowAdmins ?? true);
  const can = useHostOp("objects_protect");
  const save = useAdminCall<LockedObject[]>("objects_protect", { invalidates: ["objects_list"], onSuccess: () => { toastOk(t("admin.bases.lockSaved")); onDone?.(); }, onError: (e) => toastError(e) });
  if (!can) return null;
  const submit = () => {
    const sl = parseSlots(slots);
    if (sl === undefined) return toastError({ message: problemText({ field: "slots" }) });
    const ps = players;
    let where: ObjectProtectArgs;
    if (byEntity) {
      if (ent == null) return toastError({ message: t("admin.bases.needEntity") });
      where = { entity: ent };
    } else {
      const c = parseCoords(pos).pos;
      if (!c || !/^[0-9a-f-]{36}$/i.test(tmpl.trim())) return toastError({ message: t("admin.bases.needTemplate") });
      where = { template: tmpl.trim(), x: c.x, y: c.y, z: c.z };
    }
    const a: ObjectProtectArgs = { ...where, id: lock?.id, deny, team: team ?? undefined, players: team ? undefined : ps, slots: sl ?? undefined, label: label.trim(), allowAdmins: admins };
    const p = objectProblem(a);
    if (p) return toastError({ message: problemText(p) });
    save.mutate(a as unknown as Record<string, never>);
  };
  return (
    <Card title={lock ? t("admin.bases.lockEditTitle", { name: lock.label || lock.templateName || lock.id }) : t("admin.bases.lockNewTitle")} sub={t("admin.bases.lockSub")}>
      <div className="k-stack">
        <Toggle label={t("admin.bases.byEntity")} checked={byEntity} onChange={setByEntity} />
        {byEntity
          ? <Field label={t("admin.bases.entity")} hint={t("admin.bases.entityHint")}><NumberInput value={ent} integer min={1} max={4294967295} onCommit={(v) => setEnt(Number.isFinite(v) ? v : null)} style={{ width: 120 }} /></Field>
          : (
            <div className="ka-inline">
              <Field label={t("admin.bases.template")}><TextInput value={tmpl} onChange={(e) => setTmpl(e.target.value)} mono style={{ width: 300 }} /></Field>
              <Field label={t("admin.bases.position")}><CoordInputs value={pos} onChange={setPos} what={t("admin.bases.position")} /></Field>
            </div>
          )}
        <Field label={t("admin.bases.refuses")}>
          <div className="ka-flags">
            {OBJECT_DENY.map((d) => <label key={d}><input type="checkbox" checked={deny.includes(d)} onChange={(e) => setDeny(e.target.checked ? [...deny, d] : deny.filter((x) => x !== d))} /> {denyLabel(d)}</label>)}
          </div>
        </Field>
        <Field label={t("admin.bases.ownerTeam")}>
          <Select aria-label={t("admin.bases.ownerTeam")} value={team ?? ""} onChange={(v) => setTeam(v || null)} options={[{ value: "", label: t("admin.bases.noTeam") }, ...teams.map((x) => ({ value: x.id, label: x.name }))]} />
        </Field>
        {!team ? (
          <Field label={t("admin.bases.ownerPlayers")}>
            <div className="k-stack" style={{ gap: 4 }}>
              {players.map((s) => <div key={s} className="ka-inline"><span>{nameOf(s, teams, names)} <span className="k-hint k-mono">{s}</span></span><Button size="s" variant="ghost" onClick={() => setPlayers(players.filter((x) => x !== s))}>{t("common.remove")}</Button></div>)}
              <SteamIdPicker aria-label={t("admin.bases.addPlayer")} placeholder={t("admin.pick.player.add")} value="" exclude={players}
                onChange={(sid) => {
                  if (!sid) return;
                  const err = steamIdError(sid, true);
                  if (err) return toastError({ message: err });
                  if (!players.includes(sid)) setPlayers([...players, sid]);
                }} />
            </div>
          </Field>
        ) : null}
        <Field label={t("admin.bases.slots")} hint={t("admin.bases.slotsHint")}><TextInput value={slots} placeholder={t("admin.bases.allSlots")} onChange={(e) => setSlots(e.target.value)} mono /></Field>
        <Field label={t("admin.bases.label")} hint={t("admin.bases.labelHint")}><TextInput value={label} maxLength={LIMITS.labelMax} onChange={(e) => setLabel(e.target.value)} /></Field>
        <Toggle label={t("admin.bases.adminsToo")} checked={admins} onChange={setAdmins} />
        <div className="ka-inline">
          <Button loading={save.isPending} onClick={submit}>{lock ? t("common.save") : t("admin.bases.lock")}</Button>
          {onDone ? <Button variant="ghost" onClick={onDone}>{t("common.cancel")}</Button> : null}
        </div>
      </div>
    </Card>
  );
}

/** Rename a chest through the game's own rename (shown in the game's Rename screen; "" clears). */
export function ChestLabelCard({ entity }: { entity?: number }) {
  const t = useT();
  const has = useHostOp("chest_label");
  const [ent, setEnt] = useState<number | null>(entity ?? null);
  const [label, setLabel] = useState("");
  const save = useAdminCall<{ entity: number; label: string }>("chest_label", { invalidates: ["world_chests", "bases_list"], onSuccess: (r) => toastOk(r.label ? t("admin.bases.labelled", { label: r.label }) : t("admin.bases.labelCleared")), onError: (e) => toastError(e) });
  if (!has) return null;
  return (
    <Card title={t("admin.bases.chestLabelTitle")} sub={t("admin.bases.chestLabelSub")}>
      <div className="ka-inline">
        <NumberInput aria-label={t("admin.bases.entity")} value={ent} integer min={1} max={4294967295} onCommit={(v) => setEnt(Number.isFinite(v) ? v : null)} style={{ width: 110 }} />
        <TextInput aria-label={t("admin.bases.label")} value={label} maxLength={LIMITS.chestLabelMax} placeholder={t("admin.bases.labelClears")} onChange={(e) => setLabel(e.target.value)} />
        <Button size="s" loading={save.isPending} onClick={() => (ent == null ? toastError({ message: t("admin.bases.needEntity") }) : save.mutate({ entity: ent, label }))}>{t("admin.bases.rename")}</Button>
      </div>
    </Card>
  );
}

export function BasesUnavailable({ reason }: { reason: string }) {
  const t = useT();
  return <Banner tone="warn" title={t("admin.bases.unavailable")}>{reason}</Banner>;
}

export default withAdmin(BasesPage);
