// (0.2.0-dev.32.7) "Kiln Launcher is already running": the start waits because another Kiln Launcher holds the data
// folder (snapshot_status phase "elsewhere"; src-tauri/src/snapshot/startup.rs, src-tauri/src/peers.rs). Up to
// 0.2.0-dev.32.6 this was the beta copy's dialog with Quit only (the owner, 12-01: an older launcher still ran, hidden).
// Three ways on: Show it (the other window comes forward and this launcher quits), Close it and continue (the other one
// is asked to close; one that does not answer may be ended after a confirmation, only where the system confirms it is a
// Kiln Launcher that holds the folder), Quit.
import { useEffect, useRef, useState } from "react";
import * as api from "../api/commands";
import { Button, Modal, errorText } from "../ui";
import { useT, type TFunction } from "../i18n";

/** How often the screen tries the start again by itself. */
export const AUTO_RETRY_MS = 3000;

/** Where the screen is: asking, waiting for the other launcher, or after its answer. */
export type PeerStep = "ask" | "closing" | "ending" | "confirmEnd" | "cannotEnd" | "stillRunning" | "notShown";

/** The launcher the buttons act on (the first that holds the folder) and what may be offered for it. */
export function peerChoices(holders: api.LauncherHolder[] | undefined) {
  const target = holders?.[0];
  return { target, show: !!target?.answers, close: !!target, unknown: !target };
}

export function peerTitle(t: TFunction, holders: api.LauncherHolder[] | undefined): string {
  const version = holders?.length === 1 ? holders[0].version : null;
  return version ? t("shell.alreadyRunning.titleVersion", { version }) : t("shell.alreadyRunning.title");
}

export function AlreadyRunningBody({ holders, step, error }: { holders?: api.LauncherHolder[]; step: PeerStep; error?: string | null }) {
  const t = useT();
  const { target, unknown } = peerChoices(holders);
  const line = (() => {
    switch (step) {
      case "closing": return t("shell.alreadyRunning.closing");
      case "ending": return t("shell.alreadyRunning.ending");
      case "confirmEnd": return t("shell.alreadyRunning.endText");
      case "cannotEnd": return t("shell.alreadyRunning.cannotEnd");
      case "stillRunning": return t("shell.alreadyRunning.stillRunning");
      case "notShown": return t("shell.alreadyRunning.notShown");
      default: return unknown ? t("shell.alreadyRunning.unknown") : target && !target.answers ? t("shell.alreadyRunning.older") : null;
    }
  })();
  return <div data-testid="already-running">
    <p>{t("shell.alreadyRunning.text")}</p>
    {(step === "confirmEnd" || step === "cannotEnd") && <p>{t("shell.alreadyRunning.noAnswer")}</p>}
    {line && <p>{line}</p>}
    {error && <p role="alert">{error}</p>}
  </div>;
}

export interface AlreadyRunningActions {
  quit: () => void; show: () => void; close: () => void; end: () => void; back: () => void; retry: () => void;
}

export function AlreadyRunningFooter({ holders, step, on }: { holders?: api.LauncherHolder[]; step: PeerStep; on: AlreadyRunningActions }) {
  const t = useT();
  const { show, close, unknown } = peerChoices(holders);
  const busy = step === "closing" || step === "ending";
  const quit = <Button onClick={on.quit}>{t("shell.alreadyRunning.quit")}</Button>;
  if (step === "confirmEnd") return <>
    <Button onClick={on.back}>{t("shell.alreadyRunning.back")}</Button>
    <Button variant="danger" onClick={on.end} data-autofocus>{t("shell.alreadyRunning.endIt")}</Button>
  </>;
  if (unknown || step === "cannotEnd") return <>
    {quit}
    <Button variant="primary" onClick={on.retry}>{t("shell.alreadyRunning.tryAgain")}</Button>
  </>;
  return <>
    {quit}
    {show && step !== "notShown" && <Button onClick={on.show} disabled={busy}>{t("shell.alreadyRunning.show")}</Button>}
    {step === "stillRunning" && <Button onClick={on.retry}>{t("shell.alreadyRunning.tryAgain")}</Button>}
    {close && <Button variant="primary" onClick={on.close} loading={busy}>{t("shell.alreadyRunning.close")}</Button>}
  </>;
}

/** The screen itself (SnapshotGate shows it for phase "elsewhere"). `refresh`: read the gate's status again. */
export function AlreadyRunning({ status, refresh }: { status: api.SnapshotStartup; refresh: () => void }) {
  const t = useT();
  const [step, setStep] = useState<PeerStep>("ask");
  const [error, setError] = useState<string | null>(null);
  const { target } = peerChoices(status.holders);
  // the other launcher may close by itself (its window's own close, the old one after an update's restart): the start
  // goes on without a click. Quietly, every few seconds, while nothing else is asked of it.
  const quiet = useRef(step);
  quiet.current = step;
  useEffect(() => {
    const timer = setInterval(() => {
      if (quiet.current === "ask" || quiet.current === "stillRunning" || quiet.current === "cannotEnd" || quiet.current === "notShown")
        api.launcherPeerRetry().then(refresh, () => {});
    }, AUTO_RETRY_MS);
    return () => clearInterval(timer);
  }, [refresh]);
  const fail = (e: unknown) => { setError(errorText(e)); setStep("ask"); refresh(); };
  const goOn = async () => {
    try { await api.launcherPeerRetry(); setError(null); setStep("ask"); }
    catch (e) { setError(errorText(e)); }
    refresh();
  };
  const after = async (r: api.LauncherPeerClosed) => {
    if (r === "closed") return goOn();
    if (r === "noAnswer") return setStep(target?.canEnd ? "confirmEnd" : "cannotEnd");
    setStep("stillRunning");
  };
  const on: AlreadyRunningActions = {
    quit: () => void api.deckQuit(),
    show: async () => {
      if (!target) return;
      setError(null);
      try { if (await api.launcherPeerShow(target.pid)) void api.deckQuit(); else setStep("notShown"); } catch (e) { fail(e); }
    },
    close: async () => {
      if (!target) return;
      setError(null);
      setStep("closing");
      try { await after(await api.launcherPeerClose(target.pid, false)); } catch (e) { fail(e); }
    },
    end: async () => {
      if (!target) return;
      setStep("ending");
      try { await after(await api.launcherPeerClose(target.pid, true)); } catch (e) { fail(e); }
    },
    back: () => setStep("ask"),
    retry: () => void goOn(),
  };
  return <Modal open locked onClose={() => {}} title={peerTitle(t, status.holders)}
    footer={<AlreadyRunningFooter holders={status.holders} step={step} on={on} />}>
    <AlreadyRunningBody holders={status.holders} step={step} error={error} />
  </Modal>;
}
