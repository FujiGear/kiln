import { useQuery, useQueryClient } from "@tanstack/react-query";
import { useEffect, useState } from "react";
import * as api from "../api/commands";
import { invalidateGame, qk, useGame, useGameStatus } from "../api/hooks";
import { useT } from "../i18n";
import { Banner, Button, Modal, runTask } from "../ui";
import { toast } from "../ui/Toast";

export function DatapackHost() {
  const [pending, setPending] = useState<string[]>([]);
  useEffect(() => {
    if (!api.isTauri()) return;
    let live = true;
    let off: (() => void) | undefined;
    const take = async () => {
      const links = await api.datapackLinks().catch(() => []);
      if (live && links.length) setPending((current) => [...new Set([...current, ...links])].slice(0, 20));
    };
    void api.onKilnEvent("kiln://datapack-link", () => void take()).then((unlisten) => {
      if (!live) { unlisten(); return; }
      off = unlisten;
      void take();
    }).catch(() => { if (live) void take(); });
    return () => { live = false; off?.(); };
  }, []);
  const link = pending[0];
  return link ? <DatapackReview key={link} link={link} close={() => setPending((all) => all.slice(1))} /> : null;
}

function DatapackReview({ link, close }: { link: string; close: () => void }) {
  const t = useT();
  const qc = useQueryClient();
  const { game, loading } = useGame();
  const status = useGameStatus(game?.id);
  const [pack, setPack] = useState<api.DatapackPreview>();
  const [error, setError] = useState<string>();
  const [busy, setBusy] = useState(false);
  useEffect(() => {
    let live = true;
    void api.datapackPreview(link).then((p) => { if (live) setPack(p); })
      .catch((e) => { if (live) setError(api.toKilnError(e).message); });
    return () => { live = false; };
  }, [link]);

  const runtimeMissing = status.data?.runtime.installed === false;
  const target = useQuery({
    queryKey: ["datapack_target", game?.id, pack?.id],
    queryFn: () => api.datapackTarget(game!.id, pack!.id),
    enabled: !!game && !!pack && !runtimeMissing,
    refetchOnWindowFocus: false,
    retry: false,
  });
  const reviewed = target.isSuccess && !target.isFetching ? target.data : undefined;
  const targetError = target.error && !runtimeMissing ? api.toKilnError(target.error).message : undefined;
  const add = async () => {
    if (!game || !pack || !reviewed || busy || runtimeMissing) return;
    setError(undefined);
    setBusy(true);
    try {
      const result = await runTask<api.AddReport>(() => api.datapackAdd(game.id, link, reviewed), { quiet: true });
      const name = pack.name;
      void qc.invalidateQueries({ queryKey: ["library_list"] });
      if (result.profileId) void qc.invalidateQueries({ queryKey: qk.profile(result.profileId) });
      invalidateGame(qc, game.id);
      if (result.profileName) toast.ok(t("datapackImport.addedTo", { name, profile: result.profileName }), result.running ? t("datapackImport.restart") : undefined);
      else toast.info(t("datapackImport.addedToLibrary", { name }), result.libraryOnly ?? undefined);
      close();
    } catch (e) {
      const failure = api.toKilnError(e);
      if (failure.code !== "canceled") setError(failure.message);
      if (failure.code === "conflict") void target.refetch();
      setBusy(false);
    }
  };

  return <Modal open onClose={close} locked={busy} title={t("datapackImport.title")}
    footer={<><Button disabled={busy} onClick={close}>{t("common.cancel")}</Button>
      {pack && <Button variant="primary" disabled={busy || !game || !reviewed || runtimeMissing}
        onClick={() => void add()}>{t(busy ? "datapackImport.adding" : reviewed?.kind === "library" ? "datapackImport.saveToLibrary" : reviewed?.previous ? "datapackImport.update" : "datapackImport.add")}</Button>}</>}>
    {pack ? <>
      <p><strong>{pack.name}</strong> · {pack.version}<br /><code>{pack.id}</code></p>
      {reviewed && <p>{t(`datapackImport.${reviewed.kind}`, { name: reviewed.profileName })}</p>}
      {reviewed?.previous && <p>{t("datapackImport.currentVersion", { version: reviewed.previous.version })}</p>}
      {pack.sections.length > 0 && <ul>{pack.sections.slice(0, 12).map(({ name, count, all }) => {
        const key = `datapackImport.section.${name}`;
        const label = t(key);
        return <li key={name}>{label === key ? name : label} · {count}{all && <> · {t("datapackImport.all")}</>}</li>;
      })}{pack.sections.length > 12 && <li>{t("datapackImport.moreSections", { count: pack.sections.length - 12 })}</li>}</ul>}
      <DatapackFiles pack={pack} />
      {!loading && !game && <Banner tone="warn">{t("datapackImport.findGame")}</Banner>}
      {runtimeMissing && <Banner tone="warn">{t("datapackImport.installKiln")}</Banner>}
    </> : !error && <p role="status">{t("datapackImport.loading")}</p>}
    {(targetError || error) && <div role="alert"><Banner tone="err">{targetError || error}</Banner></div>}
  </Modal>;
}

/** The two files Add writes, kept as escaped text even when a web link carries HTML. */
export function DatapackFiles({ pack }: { pack: Pick<api.DatapackPreview, "manifest" | "changes"> }) {
  const t = useT();
  return <details>
    <summary>{t("datapackImport.viewJson")}</summary>
    <p><code>kiln.mod.json</code></p>
    <pre tabIndex={0} style={{ maxHeight: "12rem", overflow: "auto", whiteSpace: "pre-wrap", overflowWrap: "anywhere" }}>{pack.manifest}</pre>
    <p><code>content/changes.json</code></p>
    <pre tabIndex={0} style={{ maxHeight: "12rem", overflow: "auto", whiteSpace: "pre-wrap", overflowWrap: "anywhere" }}>{pack.changes}</pre>
  </details>;
}
