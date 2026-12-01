// /servers/:id/admin/zones: protection zones (kiln.gameplay through zones_list/zones_add/
// zones_remove): areas where only their owners (and admins, if allowed) may build, dig, open things, loot or craft, and
// where enemies don't spawn. The zones table and, beside it, the form (add a zone, or change the selected one). The
// centre comes from a player, the map or typed numbers. On Kilnwarden (useProtectFeatures) a zone may also be a
// safe zone or a PvP zone, cover only some kinds of hosts, refuse item moves and Flame Altar actions, and follow a
// base's box; "Add a zone" starts with the presets' tiles (PvP zone, Safe zone, Custom: pages/zones/ZoneKinds.tsx), a
// zone may heal the players inside and keep enemies off them where the server lists those effects, and the table says
// each zone's kind. Since 0.2.0-dev.32.3 a zone there is a sphere or a box with a size per side (pages/zones/
// ZoneShape.tsx: the box seen from above with a handle on each side and corner, a chip per side, the height; "Shape it on
// the map" for the map's handles). The Kiln Launcher's page shows none of that (owner 2026-11-29); a box opened there
// says its size and keeps it.
import { useQueryClient } from "@tanstack/react-query";
import { useEffect, useRef, useState, type Dispatch, type SetStateAction } from "react";
import { useNavigate } from "react-router-dom";
import { useAdminCall, useAdminQuery, useAdminState, type AdminPlayer } from "../../api/admin";
import { useT } from "../../i18n";
import { CoordInputs, NeedsOp, round1, steamIdError, useServerId, withAdmin } from "../common";
import { Choice, Stepper } from "../pick/controls";
import { NamedPicker, PlayerHere } from "../pick/OptionPicker";
import { SteamIdPicker } from "../pick/PlayerPicker";
import { OfflineNote } from "../ConnectionBar";
import { knownPlayers, useHistory } from "../history";
import type { GameplayStatus, PermissionsModel, Zone } from "../types";
import { zoneHookNotices } from "../zoneHookState";
import { ACTIONS, HEAL_MAX, HEAL_MIN, MORE_ACTIONS, SAFE_HEAL, actionHint, actionLabel, blankZone, presetFields, useMapFocus, useMapZoneEdit, useZoneDraft, zoneArgs, zoneCalmNote, zoneKind, zoneShapeForm, zoneShapesOf, type ZoneForm, type ZoneKind, type ZoneRow } from "../zones";
import { KINDS, useProtectFeatures, type Base } from "../api/protect-admin";
import { Box, Circle, MoreHorizontal } from "lucide-react";
import { Badge, Banner, Button, Field, Menu, NameId, Page, PageHeader, Slider, SplitPage, Table, TextInput, Toggle, confirm, fmtPos, toastError, toastOk } from "../ui";
import { SAFE_FX_NEW, ZoneKindTiles, zoneEffectsOf, type ZoneEffects, type ZoneFx } from "./zones/ZoneKinds";
import { BoxEditor, ZoneShapeTiles } from "./zones/ZoneShape";
import { boxFromRadius, boxShort, boxText, okSize } from "../map/zonebox";

/** A zone row is a box of its own (not a base's). */
const ownBox = (z: Zone) => (z as ZoneRow).shape === "box" && !(z as ZoneRow).base && okSize((z as ZoneRow).size);

function ZonesPage() {
  const t = useT();
  const id = useServerId();
  const qc = useQueryClient();
  const nav = useNavigate();
  const st = useAdminState();
  const players = st.state?.players ?? [];
  const zones = useAdminQuery<Zone[]>("zones_list", {}, { refetchInterval: 6000 });
  const gp = useAdminQuery<GameplayStatus>("gameplay_status", {}, { refetchInterval: 10_000 });
  const perms = useAdminQuery<PermissionsModel>("permissions_get", {}, { staleTime: 30_000 });
  const hist = useHistory(id);
  const [form, setForm] = useState<ZoneForm>(blankZone);
  const draft = useZoneDraft();
  const focus = useMapFocus((s) => s.set);
  const extended = useProtectFeatures();
  const bases = useAdminQuery<Base[]>("bases_list", {}, { enabled: extended, staleTime: 10_000 });
  // Kilnwarden: the kind of zone the form is for (a preset, or the full form); null: none picked yet, the form is
  // the tiles alone. `tiles`: the form shows them (a new zone, or a changed one that is exactly a preset: picking
  // another kind then drops nothing the zone has). The Kiln Launcher's form is always the full one.
  const [kind, setKind] = useState<ZoneKind | null>(null);
  const [tiles, setTiles] = useState(true);
  // what the safe tile's heal switch gives: the preset's rate, or a changed zone's own
  const healRate = useRef(SAFE_HEAL);
  // a changed zone's radius as zones_list gave it: the form shows whole metres (its slider and box take integers), and a
  // save that leaves them as shown sends the zone's own radius back (a zone made on the map may be 25.5 m)
  const keptRadius = useRef<number | null>(null);
  // a changed Safe zone's own switches (null: a new zone, or a changed zone of another kind). Picking "Safe zone" starts
  // its switches there: a new zone starts with healing off and enemies kept off (SAFE_FX_NEW), a changed Safe zone with
  // its own heal and calm, also after another kind was picked in between
  const editedFx = useRef<ZoneFx | null>(null);
  const safeStart = (): ZoneFx => editedFx.current ?? SAFE_FX_NEW;
  const blank = () => { setForm(blankZone()); setKind(null); setTiles(true); healRate.current = SAFE_HEAL; keptRadius.current = null; editedFx.current = null; };
  useEffect(() => {
    if (!draft.draft) return;
    setForm((f) => ({ ...(f.editing ? blankZone() : f), x: String(round1(draft.draft!.x)), y: String(round1(draft.draft!.y)), z: String(round1(draft.draft!.z)) }));
    // the map's "Owners…" comes here for the full form
    if (form.editing || kind === null) { setKind("custom"); setTiles(true); }
    if (form.editing) editedFx.current = null;
    draft.set(null);
    toastOk(t("admin.zones.centreFromMap"), t("admin.zones.centreFromMapDetail"));
  }, [draft]);
  const setList = (r: Zone[]) => qc.setQueriesData({ queryKey: ["admin", id, "zones_list"] }, r);
  const add = useAdminCall<Zone[]>("zones_add", { onSuccess: (r) => { setList(r); toastOk(form.editing ? t("admin.zones.saved", { name: form.name.trim() }) : t("admin.zones.added", { name: form.name.trim() })); blank(); }, onError: (e) => toastError(e), invalidates: ["gameplay_status"] });
  const remove = useAdminCall<Zone[]>("zones_remove", { onSuccess: (r) => setList(r), onError: (e) => toastError(e), invalidates: ["gameplay_status"] });

  // owner names: players online, the launcher's history, the permission file's notes
  const names = new Map<string, string>();
  for (const k of knownPlayers(hist, perms.data?.players ?? {})) if (k.name) names.set(k.steamId, k.name);
  for (const p of players) if (p.steamId && p.name) names.set(p.steamId, p.name);
  const g = gp.data;
  const effects = zoneEffectsOf(extended ? g : null);
  const shapes = zoneShapesOf(extended ? g : null);
  // the zone being changed is a box of its own as saved (its "Shape it on the map")
  const savedBox = form.editing && (zones.data ?? []).some((z) => z.name === form.name && ownBox(z));
  const save = async () => {
    const r = zoneArgs(form, extended, effects.list, shapes);
    if (r.error) return toastError({ message: r.error });
    const kept = keptRadius.current;
    if (form.editing && kept !== null && typeof r.args!.radius === "number" && form.radius === String(Math.round(kept))) r.args!.radius = kept;
    // a zone that refuses nothing (a PvP or safe zone) keeps nobody from anything: no owners to ask about
    if (!form.owners.length && form.deny.length && !(await confirm({ title: t("admin.zones.noOwnersTitle"), body: <p>{form.allowAdmins ? t("admin.zones.noOwnersAdmins") : t("admin.zones.noOwnersBody")}</p>, ok: t("admin.zones.addAnyway") }))) return;
    add.mutate(r.args!);
  };
  const edit = (zone: Zone) => {
    const z = zone as ZoneRow;
    keptRadius.current = z.radius;
    setForm({ name: z.name, x: String(z.pos.x), y: String(z.pos.y), z: String(z.pos.z), radius: String(Math.round(z.radius)), deny: [...z.deny], owners: [...z.owners], allowAdmins: z.allowAdmins, editing: true, kinds: z.kinds ?? null, pvp: z.pvp ?? null, base: z.base ?? null, heal: z.heal ?? null, calm: !!z.calm,
      // a box and its sides (each brought into 1 to 4000 m); a box listed without sides (an older Kiln.Admin) a sphere
      ...zoneShapeForm(z) });
    const k = zoneKind(z);
    setKind(k);
    setTiles(k !== "custom");
    healRate.current = z.heal ?? SAFE_HEAL;
    editedFx.current = k === "safe" ? { heal: z.heal != null, calm: !!z.calm } : null;
  };
  // picking a preset makes the form that preset (it refuses nothing and has no owners); the full form keeps what is there
  const pickKind = (k: ZoneKind) => {
    setKind(k);
    if (k !== "custom") setForm((f) => ({ ...f, ...presetFields(k, k === "safe" && kind === "safe" ? { heal: f.heal != null, calm: !!f.calm } : safeStart(), healRate.current) }));
  };
  const notices = zoneHookNotices(g);
  // a calm zone that keeps no enemy off now says so, once, with the server's reason
  const calmNote = extended ? (zones.data ?? []).map((z) => zoneCalmNote(z as ZoneRow)).find(Boolean) : null;
  if (calmNote) notices.push(calmNote);
  return (
    <Page fill>
      <PageHeader title={t("admin.zones.title")} sub={shapes.includes("box")
        ? (g?.available ? t("admin.zones.subDeniedShapes", { count: g.denied ?? 0 }) : t("admin.zones.subShapes"))
        : (g?.available ? t("admin.zones.subDenied", { count: g.denied ?? 0 }) : t("admin.zones.sub"))} />
      <OfflineNote />
      <NeedsOp ops={["zones_list", "zones_add", "zones_remove"]} what={t("admin.zones.title")}>
        {g && !g.available ? <Banner tone="warn" title={t("admin.zones.notAvailable")}>{t("admin.zones.noGameplay")}</Banner> : null}
        {notices.length ? <Banner tone="warn" title={t("admin.zones.status")}>{notices.join(" ")}</Banner> : null}
        <SplitPage form aside={<ZoneFormCard form={form} setForm={setForm} players={players} names={names} onSave={save} saving={add.isPending} extended={extended} bases={bases.data ?? []}
          kind={extended ? kind : "custom"} tiles={extended && tiles} onKind={pickKind} effects={effects} healRate={healRate} safeFx={safeStart()} onCancel={blank}
          shapes={shapes} savedBox={savedBox} onShapeOnMap={() => { useMapZoneEdit.getState().set(form.name); nav("../map"); }} />}>
          <Table
            aria-label={t("admin.zones.tableLabel")}
            fill
            rows={zones.data ?? []}
            rowKey={(z) => z.name}
            selectedKey={form.editing ? form.name : null}
            onRowClick={edit}
            columns={[
              { key: "n", header: t("admin.zones.colZone"), render: (zone) => {
                const z = zone as ZoneRow;
                const where = z.active === false ? t("admin.zones.inactive") : fmtPos(z.pos);
                if (!extended) return <span><NameId name={z.name} id={where} /></span>;
                // Kilnwarden: the name, then what the zone is, then where (the first to give way in a narrow column)
                const calmOff = zoneCalmNote(z);
                return (
                  <span className="ka-zone-cell" title={z.name}>
                    <b>{z.name}</b>
                    <span className="ka-zone-badges">
                      {z.pvp ? <Badge tone={z.pvp === "safe" ? "ok" : "ember"}>{t(`admin.zones.pvp.${z.pvp}`)}</Badge> : null}
                      {z.heal != null ? <Badge tone="ok">{t("admin.zones.fx.healsRate", { n: z.heal })}</Badge> : null}
                      {z.calm ? <Badge tone={calmOff ? "warn" : "ok"} title={calmOff ?? undefined}>{calmOff ? t("admin.zones.fx.calmIdle") : t("admin.zones.fx.calms")}</Badge> : null}
                      {z.base ? <Badge tone="info">{t("admin.zones.fx.followsBase")}</Badge> : null}
                    </span>
                    <span className="k-mono">{where}</span>
                  </span>
                );
              }, sort: (a, b) => a.name.localeCompare(b.name), ...(extended ? { width: "minmax(0, 1.6fr)" } : {}) },
              { key: "d", header: t("admin.zones.colRefuses"), render: (z) => { const list = z.deny.map((a) => actionLabel(a)).join(", "); return <span className="k-muted" title={list} style={{ fontSize: 15.5 }}>{list || (extended ? t("admin.zones.fx.refusesNothing") : "")}</span>; } },
              { key: "o", header: t("admin.zones.colOwners"), render: (z) => {
                // a zone that refuses nothing keeps nobody from anything: it has no owners to name
                if (extended && !z.deny.length && !z.owners.length) return <span className="k-muted">–</span>;
                const list = z.owners.map((o) => names.get(o) ?? o).join(", ");
                return <span title={z.owners.join(", ")} style={{ fontSize: 15.5 }}>{list || <span className="k-muted">{t("admin.zones.nobody")}</span>}{z.allowAdmins ? <span className="k-muted">{t("admin.zones.andAdmins")}</span> : null}</span>;
              } },
              // Kilnwarden: each zone's shape and size (a box per side, a sphere its radius, a base zone its base's box); the
              // Kiln Launcher: the radius, and a box's sides where there is a box
              extended
                ? { key: "r", header: t("admin.zones.shape.colSize"), width: "minmax(118px, auto)", align: "right", render: (zone) => {
                  const z = zone as ZoneRow;
                  const box = z.shape === "box" && okSize(z.size);
                  return (
                    <span className="ka-zone-size k-mono" title={z.base ? t("admin.zones.fx.followsBase") : box ? boxText(z.size!) : undefined} data-shape={box ? "box" : "sphere"}>
                      {box ? <Box aria-label={t("admin.zones.shape.box")} /> : <Circle aria-label={t("admin.zones.shape.sphere")} />}
                      {box ? boxShort(z.size!) : t("admin.zones.metres", { n: Math.round(z.radius) })}
                    </span>
                  );
                }, sort: (a, b) => a.radius - b.radius }
                : { key: "r", header: t("admin.zones.colRadius"), width: (zones.data ?? []).some(ownBox) ? "minmax(70px, auto)" : "70px", align: "right", render: (z) => <span className="k-mono" title={ownBox(z) ? boxText((z as ZoneRow).size!) : undefined}>{ownBox(z) ? boxShort((z as ZoneRow).size!) : t("admin.zones.metres", { n: Math.round(z.radius) })}</span>, sort: (a, b) => a.radius - b.radius },
              { key: "a", header: <span className="k-sr-only">{t("admin.zones.colActions")}</span>, width: "32px", align: "right", render: (z) => (
                <span onClick={(e) => e.stopPropagation()}>
                  <Menu label={t("admin.zones.moreFor", { name: z.name })} icon={<MoreHorizontal />} size="s" items={[
                    { label: t("admin.zones.showOnMap"), onSelect: () => { focus({ x: z.pos.x, z: z.pos.z, zoom: 6 }); nav("../map"); } },
                    { label: t("admin.zones.change"), onSelect: () => edit(z) },
                    { label: t("common.remove"), danger: true, onSelect: async () => { if (await confirm({ title: t("admin.zones.removeTitle", { name: z.name }), body: <p>{t("admin.zones.removeBody")}</p>, ok: t("common.remove"), danger: true })) remove.mutate({ name: z.name }, { onSuccess: () => toastOk(t("admin.zones.removed", { name: z.name })) }); } },
                  ]} />
                </span>
              ) },
            ]}
            empty={t("admin.zones.empty")}
          />
        </SplitPage>
      </NeedsOp>
    </Page>
  );
}

/** The form beside the table. `kind`: what it is for ("custom": the full form, always so in the Kiln Launcher; a preset:
 *  name, radius and centre only; null: no kind picked yet, the tiles alone). `tiles`: Kilnwarden's kind tiles lead it. */
function ZoneFormCard({ form: f, setForm, players, names, onSave, saving, extended, bases, kind, tiles, onKind, effects, healRate, safeFx, onCancel, shapes, savedBox, onShapeOnMap }: {
  form: ZoneForm; setForm: Dispatch<SetStateAction<ZoneForm>>; players: AdminPlayer[]; names: Map<string, string>; onSave: () => void; saving: boolean; extended: boolean; bases: Base[];
  kind: ZoneKind | null; tiles: boolean; onKind: (k: ZoneKind) => void; effects: ZoneEffects; healRate: { current: number }; safeFx: ZoneFx; onCancel: () => void;
  /** the zone shapes the server takes (Kilnwarden); `savedBox`: the zone being changed is a box as saved */
  shapes: string[]; savedBox: boolean; onShapeOnMap: () => void;
}) {
  const t = useT();
  const set = (p: Partial<ZoneForm>) => setForm({ ...f, ...p });
  const boxes = shapes.includes("box");
  const owners =[...new Set([...players.map((p) => p.steamId).filter(Boolean) as string[], ...f.owners, ...names.keys()])];
  const full = kind === "custom";
  return (
    <form className="k-stack" style={{ gap: 12 }} onSubmit={(e) => { e.preventDefault(); if (kind) onSave(); }}>
      <div>
        <span className="k-card-title">{f.editing ? t("admin.zones.changeName", { name: f.name }) : t("admin.zones.addZoneTitle")}</span>
        {full && !extended ? <div className="k-hint">{t("admin.zones.formHint")}</div> : null}
      </div>
      {tiles ? (
        <ZoneKindTiles value={kind} onChange={onKind} last="tile" effects={effects} healRate={f.heal ?? healRate.current}
          fx={kind === "safe" ? { heal: f.heal != null, calm: !!f.calm } : safeFx} onFx={(fx) => set({ heal: fx.heal ? f.heal ?? healRate.current : null, calm: fx.calm })} />
      ) : null}
      {/* (one more box around the fields than before: Kilnwarden's rise in when a kind is picked; the launcher's look is the same) */}
      {kind ? <div className={extended ? "k-stack ka-zone-fields" : "k-stack"} key={full ? "full" : "preset"} style={{ gap: 12 }}>
      {/* Kilnwarden: under the tiles, so they stay where they are when the full form is picked */}
      {full && extended ? <div className="k-hint">{t("admin.zones.formHint")}</div> : null}
      <Field label={t("admin.zones.name")} hint={f.editing ? t("admin.zones.nameHintEdit") : t("admin.zones.nameHintAdd")} htmlFor="zone-name">
        <TextInput id="zone-name" value={f.name} maxLength={64} readOnly={f.editing} placeholder={t("admin.zones.namePlaceholder")} onChange={(e) => set({ name: e.target.value })} />
      </Field>
      {extended && full ? (
        <>
          <Field label={t("admin.zones.pvpLabel")} hint={t("admin.zones.pvpHint")}>
            <Choice aria-label={t("admin.zones.pvpLabel")} value={f.pvp ?? ""} onChange={(v) => set({ pvp: (v || null) as ZoneForm["pvp"] })} options={[{ value: "", label: t("admin.zones.pvp.none") }, { value: "safe", label: t("admin.zones.pvp.safe") }, { value: "arena", label: t("admin.zones.pvp.arena") }]} />
          </Field>
          <Field label={t("admin.zones.baseLabel")} hint={t("admin.zones.baseHint")}>
            <NamedPicker aria-label={t("admin.zones.baseLabel")} kind="base" value={f.base ?? null} onChange={(base) => set({ base })} none={t("admin.zones.noBase")}
              options={bases.filter((b) => b.present || b.key === f.base).map((b) => ({ id: b.key, name: b.name || t("admin.bases.unnamed"), ref: b.key }))} />
          </Field>
        </>
      ) : null}
      {f.base && extended && full ? null : <>
      {extended ? (
        <Field label={t("admin.zones.shape.label")}>
          {/* switching keeps the other shape's values: the radius while it is a box (brought into a sphere's 1 to 2000 m:
              a large box's listed radius, half its floor's diagonal, may be more), the sides while it is a sphere */}
          <ZoneShapeTiles value={f.shape ?? "sphere"} boxes={boxes} onChange={(shape) => set({ shape, size: f.size ?? boxFromRadius(Number(f.radius)),
            ...(shape === "sphere" && Number(f.radius) > 2000 ? { radius: "2000" } : {}) })} />
        </Field>
      ) : null}
      {extended && boxes && f.shape === "box" && f.size ? (
        <div className="k-stack" style={{ gap: 8 }}>
          <BoxEditor size={f.size} onSize={(size, shift) => {
            // a side dragged on the plan moves the centre with it (the opposite side stays). Each step is added to the
            // form as it is now (not as this render saw it), so steps that come before a render are never lost
            setForm((cur) => {
              const x = Number(cur.x), z = Number(cur.z);
              return { ...cur, size, ...(shift && cur.x.trim() !== "" && cur.z.trim() !== "" && Number.isFinite(x) && Number.isFinite(z) ? { x: String(round1(x + shift.dx)), z: String(round1(z + shift.dz)) } : {}) };
            });
          }} />
          {savedBox ? (
            <div className="ka-inline" style={{ flexWrap: "wrap", gap: 8 }}>
              <Button size="s" variant="secondary" onClick={onShapeOnMap} data-testid="zone-shape-on-map">{t("admin.zones.shape.onMap")}</Button>
              <span className="k-hint">{t("admin.zones.shape.onMapHint")}</span>
            </div>
          ) : null}
        </div>
      ) : f.editing && f.shape === "box" && okSize(f.size) ? (
        // no box editor here (the Kiln Launcher, or a server that does not list "box"): a box keeps its shape and size
        // when saved (no radius is sent for it), and a size changed here would not be sent
        <p className="k-hint" data-testid="zone-kept-box">{t("admin.zones.shape.keptBox", { size: boxText(f.size) })}</p>
      ) : (
      <Field label={t("admin.zones.radiusLabel")} htmlFor="zone-r">
        <Slider id="zone-r" aria-label={t("admin.zones.radiusLabel")} value={Number(f.radius) >= 1 ? Number(f.radius) : 30} min={1} max={2000} step={5} integer onCommit={(r) => set({ radius: String(r) })} />
      </Field>
      )}
      <Field label={t("admin.zones.centre")}>
        <CoordInputs value={{ x: f.x, y: f.y, z: f.z }} onChange={(c) => set(c)} what={t("admin.zones.centre")} />
        {/* where somebody stands: one click on the player (it was a native select and a Use button) */}
        <PlayerHere players={players} caption={t("admin.zones.orWhere")} label={(name) => t("admin.zones.whereStands", { name })} onPick={(p) => {
          if (!p.pos) return toastError({ message: t("admin.zones.noPlayerPos") });
          // (a preset has no owners: the player whose spot it is becomes one only in the full form)
          set({ x: String(round1(p.pos.x)), y: String(round1(p.pos.y)), z: String(round1(p.pos.z)), owners: full && !f.editing && p.steamId && !f.owners.includes(p.steamId) ? [...f.owners, p.steamId] : f.owners });
        }} />
      </Field>
      </>}
      {full ? <>
      <Field label={t("admin.zones.refuseInside")}>
        <div className="ka-flags">
          {(extended ? [...ACTIONS, ...MORE_ACTIONS] : ACTIONS).map((a) => (
            <label key={a} title={actionHint(a)}>
              <input type="checkbox" checked={f.deny.includes(a)} onChange={(e) => set({ deny: e.target.checked ? [...f.deny, a] : f.deny.filter((x) => x !== a) })} /> {actionLabel(a)}
            </label>
          ))}
        </div>
      </Field>
      {extended ? (
        <Field label={t("admin.zones.kindsLabel")} hint={t("admin.zones.kindsHint")}>
          <div className="ka-flags">
            {KINDS.map((k) => (
              <label key={k}>
                <input type="checkbox" checked={!!f.kinds?.includes(k)} onChange={(e) => set({ kinds: e.target.checked ? [...(f.kinds ?? []), k] : (f.kinds ?? []).filter((x) => x !== k) })} /> {t(`admin.bases.kind.${k === "other" ? "misc" : k}`)}
              </label>
            ))}
          </div>
        </Field>
      ) : null}
      {extended && (effects.heal || effects.calm) ? (
        <Field label={t("admin.zones.fx.title")}>
          <div className="k-stack" style={{ gap: 8 }}>
            {effects.heal ? (
              <>
                <Toggle checked={f.heal != null} onChange={(on) => set({ heal: on ? healRate.current : null })} label={t("admin.zones.fx.heal")} />
                {f.heal != null ? (
                  <div className="ka-inline ka-zone-heal">
                    <span className="k-hint">{t("admin.zones.fx.healRate")}</span>
                    <Stepper label={t("admin.zones.fx.healRate")} value={f.heal} integer min={HEAL_MIN} max={HEAL_MAX} step={1} unit="%" onCommit={(v) => { if (v != null) { healRate.current = v; set({ heal: v }); } }} />
                  </div>
                ) : null}
              </>
            ) : null}
            {effects.calm ? <Toggle checked={!!f.calm} onChange={(calm) => set({ calm })} label={t("admin.zones.fx.calm")} hint={t("admin.zones.fx.calmHint")} /> : null}
            {effects.calmOff !== null && f.calm ? <p className="ka-zkind-note warn">{effects.calmOff ? t("admin.zones.fx.calmOffWhy", { reason: effects.calmOff }) : t("admin.zones.fx.calmOff")}</p> : null}
          </div>
        </Field>
      ) : null}
      <Field label={t("admin.zones.ownersLabel")}>
        <div className="ka-flags">
          {owners.length ? owners.map((o) => (
            <label key={o} title={o}>
              <input type="checkbox" checked={f.owners.includes(o)} onChange={(e) => set({ owners: e.target.checked ? [...f.owners, o] : f.owners.filter((x) => x !== o) })} />
              {names.get(o) ?? o}
            </label>
          )) : <span className="k-hint">{t("admin.zones.noKnownPlayers")}</span>}
        </div>
        <SteamIdPicker aria-label={t("admin.zones.addOwner")} placeholder={t("admin.pick.player.add")} value="" exclude={f.owners}
          onChange={(sid) => {
            if (!sid) return;
            const err = steamIdError(sid, true);
            if (err) return toastError({ message: err });
            if (!f.owners.includes(sid)) set({ owners: [...f.owners, sid] });
          }} />
      </Field>
      <Toggle checked={f.allowAdmins} onChange={(v) => set({ allowAdmins: v })} label={t("admin.zones.adminsToo")} />
      </> : null}
      <div className="k-row" style={{ justifyContent: "flex-end" }}>
        {f.editing ? <Button variant="ghost" onClick={onCancel}>{t("common.cancel")}</Button> : null}
        <Button type="submit" variant="primary" loading={saving}>{f.editing ? t("admin.zones.saveZone") : t("admin.zones.addZone")}</Button>
      </div>
      </div> : null}
    </form>
  );
}

export default withAdmin(ZonesPage);
