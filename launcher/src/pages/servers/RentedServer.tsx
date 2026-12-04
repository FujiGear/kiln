// A rented server's page (AlphaNovaLight, 0.2.0-dev.31.33): what its host's file access shows (rented_status: Kiln from
// its receipt, whose dinput8.dll, the mods, the last boot, Kilnwarden), and every change as a plan the player reads before
// anything is written: add mods (a drop, or Add mods: the Library's import, as on a server on this PC), switch one off or
// on, remove one (a copy is kept), put a backup back, install or update Kiln from a runtime bundle. Writing a plan backs
// up first (rented_apply). No process control: the host starts, stops and restarts it from its own panel (linked when
// the player gave it), and Kilnwarden, when installed, is named for live control. Missing password: asked; a host key or
// certificate that changed: shown with both fingerprints before it is trusted again.
import { useQuery, useQueryClient } from "@tanstack/react-query";
import { useCallback, useEffect, useState } from "react";
import { useNavigate } from "react-router-dom";
import * as api from "../../api/commands";
import type { ServerAddPlan, TaskId } from "../../api/commands";
import { qk } from "../../api/hooks";
import { Badge, Banner, Button, Card, ConfirmDanger, EmptyState, Field, Modal, Skeleton, TextInput, Toggle, fmtBytes, pickPaths, runTask, toast } from "../../ui";
import { useT } from "../../i18n";
import { PICK, PackSection, useServerDrop } from "./ServerModsDrop";
import { packSections } from "./serverAddMods";
import { sk, useServer } from "./serverApi";
import { RentedLinkDialog, TrustCard } from "./RentedLink";
import {
  changeCounts, changePath, kilnOffer, needsSecret, needsStopped, rentedApply, rentedBackups, rentedDiscard, rentedDropPlan, rentedGet, rentedKilnPlan,
  rentedPlan, rentedSecret, rentedStatus, rentedTrust, rk, trustOf, unreachable,
  type Change, type RentedApplied, type RentedPlan, type RentedRequest, type RentedStatus, type TrustRequest,
} from "./rentedApi";

type Phase = "reading" | "ready" | "secret" | "trust" | "failed";

function opWord(c: Change, t: ReturnType<typeof useT>): string {
  return t(`servers.rented.plan.op.${c.op}`);
}

/** The plan, before anything is written. */
function PlanReview({ plan, onWrite, onCancel, busy }: { plan: RentedPlan; onWrite: () => void; onCancel: () => void; busy: boolean }) {
  const t = useT();
  const [stopped, setStopped] = useState(false);
  const stop = needsStopped(plan);
  const n = changeCounts(plan.changes);
  const empty = plan.changes.length === 0;
  return (
    <Modal open onClose={busy ? () => {} : onCancel} locked={busy} width={640} title={plan.title}
      footer={<>
        <Button variant="ghost" onClick={onCancel} disabled={busy}>{empty ? t("common.close") : t("common.cancel")}</Button>
        {!empty && <Button variant="primary" onClick={onWrite} loading={busy} disabled={stop && !stopped} data-testid="rented-write">{t("servers.rented.plan.write")}</Button>}
      </>}>
      <div className="k-stack" data-testid="rented-plan">
        {!empty && (
          <p>{t("servers.rented.plan.summary", { add: n.add, replace: n.replace, remove: n.remove, move: n.move, switch: n.switch, bytes: fmtBytes(plan.uploadBytes) })}</p>
        )}
        <ul className="k-rented-changes" aria-label={t("servers.rented.plan.changes")}>
          {plan.changes.map((c, i) => (
            <li key={i} data-op={c.op}>
              <Badge tone={c.op === "remove" ? "warn" : c.op === "add" ? "ok" : "info"}>{opWord(c, t)}</Badge>{" "}
              <code className="k-mono">{changePath(c)}</code>
              {"bytes" in c && c.bytes > 0 && <span className="k-hint"> {fmtBytes(c.bytes)}</span>}
            </li>
          ))}
        </ul>
        {!empty && <p className="k-hint">{t("servers.rented.plan.backup")}</p>}
        {plan.notes.map((x, i) => <p key={i} className="k-hint">{x}</p>)}
        {stop && !empty && (
          <Toggle checked={stopped} onChange={setStopped} label={t("servers.rented.plan.stopped")} hint={t("servers.rented.plan.stoppedHint")} />
        )}
      </div>
    </Modal>
  );
}

/** A drop's mods, where each would go (or why not): the first step of adding. */
function DropReview({ plan, onNext, onCancel }: { plan: ServerAddPlan; onNext: () => void; onCancel: () => void }) {
  const t = useT();
  const go = plan.items.filter((i) => i.action === "new" || i.action === "update");
  const packs = packSections(plan);
  return (
    <Modal open onClose={onCancel} width={600} title={t("servers.rented.drop.title")}
      footer={<><Button variant="ghost" onClick={onCancel}>{t("common.cancel")}</Button>
        <Button variant="primary" onClick={onNext} disabled={!go.length} data-testid="rented-drop-next">{t("servers.rented.drop.next", { count: go.length })}</Button></>}>
      <ul className="k-rented-changes" data-testid="rented-drop">
        {plan.items.map((i) => (
          <li key={`${i.entry.kind}/${i.entry.id}`}>
            <Badge tone={i.action === "refused" ? "err" : i.action === "same" ? "idle" : "ok"}>{t(`servers.rented.drop.${i.action}`)}</Badge>{" "}
            <strong>{i.name}</strong> {i.entry.version}
            {i.to && i.action !== "refused" && <> <code className="k-mono">{i.to}</code></>}
            {i.reason && <div className="k-hint">{i.reason}</div>}
          </li>
        ))}
        {plan.skipped.map((s) => <li key={s.path} className="k-hint">{s.path}: {s.reason}</li>)}
      </ul>
      {/* (0.2.0-dev.32.3) a dropped modpack: what stays off the server and why, as on a server on this PC */}
      {packs.length > 0 && <div className="k-stack" style={{ gap: 12, marginTop: 12 }}>{packs.map((p) => <PackSection key={p.pack.file + p.pack.name} section={p} />)}</div>}
      {plan.notes.map((x, i) => <p key={i} className="k-hint">{x}</p>)}
    </Modal>
  );
}

function SecretPrompt({ id, onDone, onCancel, keyring }: { id: string; onDone: () => void; onCancel: () => void; keyring: boolean }) {
  const t = useT();
  const [s, setS] = useState("");
  const [remember, setRemember] = useState(keyring);
  const [busy, setBusy] = useState(false);
  const save = async () => {
    setBusy(true);
    try { await rentedSecret(id, s, remember); onDone(); } catch (e) { toast.error(e, t("servers.rented.secret.failed")); } finally { setBusy(false); }
  };
  return (
    <Modal open onClose={onCancel} title={t("servers.rented.secret.title")}
      footer={<><Button variant="ghost" onClick={onCancel}>{t("common.cancel")}</Button><Button variant="primary" onClick={() => void save()} disabled={!s} loading={busy} data-testid="rented-secret-save">{t("servers.rented.secret.use")}</Button></>}>
      <div className="k-stack">
        <p>{t("servers.rented.secret.text")}</p>
        <Field label={t("servers.rented.link.password")}>
          <TextInput type="password" value={s} onChange={(e) => setS(e.target.value)} autoComplete="current-password" data-testid="rented-secret" />
        </Field>
        <Toggle checked={remember} onChange={setRemember} disabled={!keyring} label={t("servers.rented.link.remember")} hint={keyring ? t("servers.rented.link.rememberHint") : t("servers.rented.secret.noKeyring")} />
      </div>
    </Modal>
  );
}

export default function RentedServer({ id }: { id: string }) {
  const t = useT();
  const qc = useQueryClient();
  const nav = useNavigate();
  const srv = useServer(id);
  const info = useQuery({ queryKey: rk.info(id), queryFn: () => rentedGet(id) });
  const bundles = useQuery({ queryKey: qk.runtimeList, queryFn: api.runtimeList });
  const backups = useQuery({ queryKey: rk.backups(id), queryFn: () => rentedBackups(id) });
  const [status, setStatus] = useState<RentedStatus | null>(null);
  const [phase, setPhase] = useState<Phase>("reading");
  const [failure, setFailure] = useState<{ title: string; text: string } | null>(null);
  const [trust, setTrust] = useState<TrustRequest | null>(null);
  const [plan, setPlan] = useState<RentedPlan | null>(null);
  const [drop, setDrop] = useState<ServerAddPlan | null>(null);
  const [writing, setWriting] = useState(false);
  const [busy, setBusy] = useState(false);
  const [editing, setEditing] = useState(false);
  const [removing, setRemoving] = useState(false);
  const [removeMod, setRemoveMod] = useState<string | null>(null);
  const [retry, setRetry] = useState<(() => void) | null>(null);

  /** A command's failure: the password to ask, a key to trust, or the message under `title` (what was being done:
   *  "could not reach the server" only when the connection itself failed, see `unreachable`). */
  const failed = useCallback((e: unknown, again: () => void, title?: string) => {
    if (needsSecret(e)) { setRetry(() => again); setPhase("secret"); return; }
    const tr = trustOf(e);
    if (tr) { setTrust(tr); setRetry(() => again); setPhase("trust"); return; }
    toast.error(e, title ?? t("servers.rented.failed"));
    return e;
  }, [t]);

  const read = useCallback(async () => {
    setPhase("reading");
    try {
      setStatus(await runTask<RentedStatus>(() => rentedStatus(id), { quiet: true }));
      setPhase("ready");
    } catch (e) {
      const title = unreachable(e) ? t("servers.rented.failed") : t("servers.rented.readFailed");
      if (failed(e, () => void read(), title)) { setFailure({ title, text: (e as { message?: string }).message ?? String(e) }); setPhase("failed"); }
    }
  }, [id, failed, t]);
  useEffect(() => { void read(); }, [read]);

  /** The title of a failed plan (a drop's first step too): nothing was written, and the server may well have answered. */
  const planTitle = (e: unknown) => unreachable(e) ? t("servers.rented.failed") : t("servers.rented.planFailed");
  const planWith = async (start: () => Promise<TaskId>) => {
    setBusy(true);
    try { setPlan(await runTask<RentedPlan>(start, { quiet: true })); } catch (e) { failed(e, () => void planWith(start), planTitle(e)); } finally { setBusy(false); }
  };
  const ask = (request: RentedRequest) => void planWith(() => rentedPlan(id, request));
  const write = async () => {
    if (!plan) return;
    setWriting(true);
    try {
      const r = await runTask<RentedApplied | RentedStatus>(() => rentedApply(id, plan.id), { done: t("servers.rented.plan.written"), detail: () => t("servers.rented.plan.restartHost"), quiet: true });
      setStatus("status" in r && "plan" in r ? r.status : (r as RentedStatus));
      setPlan(null);
      qc.invalidateQueries({ queryKey: rk.backups(id) });
    } catch (e) {
      // the message names the file and the step the host refused (or stopped answering at), and what to do
      failed(e, () => void write(), t("servers.rented.writeFailed"));
      setPlan(null);
      void read();
    } finally { setWriting(false); }
  };
  const cancel = async () => { setPlan(null); try { await rentedDiscard(id); } catch { /* the next read drops it too */ } };
  const onPaths = async (paths: string[]) => {
    if (!paths.length) return;
    setBusy(true);
    try { setDrop(await runTask<ServerAddPlan>(() => rentedDropPlan(id, paths), { quiet: true })); } catch (e) { failed(e, () => void onPaths(paths), planTitle(e)); } finally { setBusy(false); }
  };
  const dz = useServerDrop((p) => void onPaths(p), phase === "ready" && !plan && !drop && !busy);
  const spec = info.data?.spec;
  const offer = kilnOffer(bundles.data, status?.kiln?.version ?? null);
  const name = srv.data?.name ?? id;
  const kilnWord = !status ? "" : status.kiln ? t("servers.rented.kiln.installed", { version: status.kiln.version })
    : status.loader === "kiln" ? t("servers.rented.kiln.byHand", { version: status.loaderVersion ?? "?" })
    : status.loader === "none" ? t("servers.rented.kiln.none") : t("servers.rented.kiln.otherLoader", { loader: status.loader });
  const otherLoader = !!status && status.loader !== "none" && status.loader !== "kiln";

  return (
    <div className="k-page k-page-fill k-server k-rented" data-testid="rented-server">
      <div className="k-stop"><a className="k-link k-scrumb" href="#/servers" onClick={(e) => { e.preventDefault(); nav("/servers"); }}>{t("servers.frame.allServers")}</a></div>
      <div className="k-shead">
        <div>
          <h1>{name} <Badge tone="info">{t("servers.runner.rented")}</Badge></h1>
          <p className="k-hint" data-testid="rented-connection">{status?.connection ?? (spec ? `${spec.protocol}://${spec.user}@${spec.host}:${spec.port}${spec.dir}` : "")}</p>
        </div>
        <div className="k-row" style={{ gap: 8 }}>
          <Button onClick={() => void read()} loading={phase === "reading"} data-testid="rented-refresh">{t("servers.rented.refresh")}</Button>
          <Button onClick={() => setEditing(true)} disabled={!spec}>{t("servers.rented.edit")}</Button>
          <Button variant="danger" onClick={() => setRemoving(true)}>{t("common.remove")}</Button>
        </div>
      </div>
      <div className="k-server-page k-stack">
        <Banner tone="info" title={t("servers.rented.hostTitle")}
          actions={spec?.panelUrl ? <Button size="s" onClick={() => void api.appOpenUrl(spec.panelUrl!)} data-testid="rented-panel">{t("servers.rented.openPanel")}</Button> : undefined}>
          {t("servers.rented.hostText")}
          {status?.kilnwarden && <> {status.kilnwardenUrl ? t("servers.rented.kilnwardenAt", { version: status.kilnwarden }) : t("servers.rented.kilnwarden", { version: status.kilnwarden })}
            {status.kilnwardenUrl && <> <Button size="s" variant="ghost" onClick={() => void api.appOpenUrl(status.kilnwardenUrl!)} data-testid="rented-kilnwarden">{t("servers.rented.openKilnwarden")}</Button></>}</>}
        </Banner>
        {phase === "reading" && !status && <Skeleton lines={4} />}
        {phase === "failed" && <Banner tone="err" title={failure?.title ?? t("servers.rented.failed")} actions={<Button size="s" onClick={() => void read()}>{t("servers.activity.tryAgain")}</Button>}>{failure?.text}</Banner>}
        {phase === "trust" && trust && (
          <TrustCard trust={trust} onCancel={() => { setTrust(null); setPhase(status ? "ready" : "failed"); }} onTrust={async () => {
            // saving the key in the server's record on this PC: no connection is made, so never "could not reach"
            try { await rentedTrust(id, trust); qc.invalidateQueries({ queryKey: rk.info(id) }); setTrust(null); retry?.(); } catch (e) { toast.error(e, t("servers.rented.trust.failed")); }
          }} />
        )}
        {status && (
          <>
            <Card title={t("servers.rented.kiln.title")} sub={kilnWord}
              actions={offer && !otherLoader ? (
                <Button variant={offer.update || !status.kiln ? "primary" : "secondary"} onClick={() => void planWith(() => rentedKilnPlan(id, offer.version))} disabled={busy} data-testid="rented-kiln">
                  {status.kiln ? (offer.update ? t("servers.rented.kiln.update", { version: offer.version }) : t("servers.rented.kiln.repair")) : t("servers.rented.kiln.install", { version: offer.version })}
                </Button>) : undefined}>
              {otherLoader && <p>{t("servers.rented.kiln.otherText")}</p>}
              {!offer && <p className="k-hint">{t("servers.rented.kiln.noBundle")}</p>}
              {status.lastBoot && <p className="k-hint">{t("servers.rented.kiln.lastBoot", { when: status.lastBoot })}</p>}
            </Card>
            <Card title={t("servers.rented.mods.title")} sub={t("servers.rented.mods.sub", { count: status.mods.length })}
              actions={<Button onClick={async () => { const p = await pickPaths(PICK); if (p?.length) void onPaths(p); }} disabled={busy} data-testid="rented-add">{t("servers.rented.mods.add")}</Button>}>
              <div ref={dz.ref} {...dz.props} className={"k-rented-drop" + (dz.over ? " over" : "")} data-drop="rented" data-testid="rented-dropzone">
                {status.mods.length === 0 ? <EmptyState title={t("servers.rented.mods.none")} hint={t("servers.rented.mods.dropHint")} /> : (
                  <ul className="k-rented-mods">
                    {status.mods.map((m) => (
                      <li key={`${m.kind ?? "kiln"}/${m.folder}`} data-folder={m.folder}>
                        <Toggle checked={m.enabled} disabled={busy} aria-label={t("servers.rented.mods.switch", { name: m.id })}
                          onChange={(on) => ask({ kind: "enable", folder: m.folder, enabled: on })} />
                        <span><strong>{m.id}</strong> {m.version ?? ""} <span className="k-hint">{m.source ? t("servers.rented.mods.synced") : t("servers.rented.mods.byHand")}</span></span>
                        <Button size="s" variant="ghost" onClick={() => setRemoveMod(m.folder)} disabled={busy} data-testid={`rented-remove-${m.folder}`}>{t("common.remove")}</Button>
                      </li>
                    ))}
                  </ul>
                )}
                <p className="k-hint">{t("servers.rented.mods.dropHint")}</p>
              </div>
              {status.leftovers.length > 0 && <p className="k-hint">{t("servers.rented.mods.leftovers", { count: status.leftovers.length })}</p>}
            </Card>
            <Card title={t("servers.rented.backups.title")} sub={t("servers.rented.backups.sub")}>
              {!backups.data?.length ? <p className="k-hint">{t("servers.rented.backups.none")}</p> : (
                <ul className="k-rented-mods">
                  {backups.data.map((b) => (
                    <li key={b.name}>
                      <span><strong>{b.title}</strong> <span className="k-hint">{b.created}</span></span>
                      <Button size="s" variant="ghost" disabled={busy} onClick={() => ask({ kind: "restore", backup: b.name })}>{t("servers.rented.backups.putBack")}</Button>
                    </li>
                  ))}
                </ul>
              )}
            </Card>
          </>
        )}
      </div>
      {plan && <PlanReview plan={plan} busy={writing} onWrite={() => void write()} onCancel={() => void cancel()} />}
      {drop && <DropReview plan={drop} onCancel={() => setDrop(null)} onNext={() => {
        const entries = drop.items.filter((i) => i.action === "new" || i.action === "update").map((i) => i.entry);
        setDrop(null);
        ask({ kind: "add", entries });
      }} />}
      {phase === "secret" && <SecretPrompt id={id} keyring={info.data?.keyring ?? false} onCancel={() => setPhase(status ? "ready" : "failed")}
        onDone={() => { setPhase(status ? "ready" : "reading"); qc.invalidateQueries({ queryKey: rk.info(id) }); retry?.(); }} />}
      {editing && spec && <RentedLinkDialog open={editing} onClose={() => { setEditing(false); void read(); }} editing={{ id, name, spec }} />}
      <ConfirmDanger open={!!removeMod} onClose={() => setRemoveMod(null)} title={t("servers.rented.mods.removeTitle", { folder: removeMod ?? "" })}
        message={t("servers.rented.mods.removeText")} word={removeMod ?? ""} action={t("servers.rented.mods.planRemove")} relaxable
        onConfirm={async () => { const f = removeMod; setRemoveMod(null); if (f) ask({ kind: "remove", folder: f }); }} />
      <ConfirmDanger open={removing} onClose={() => setRemoving(false)} title={t("servers.head.removeTitle")} message={t("servers.rented.removeText")}
        word={id} action={t("common.remove")} onConfirm={async () => {
          try {
            await api.serverRemove(id, false);
            toast.ok(t("servers.head.removed", { name }), t("servers.rented.removedNote"));
            qc.invalidateQueries({ queryKey: sk.list });
            nav("/servers");
          } catch (e) { toast.error(e, t("servers.head.notRemoved")); throw e; }
        }} />
    </div>
  );
}
