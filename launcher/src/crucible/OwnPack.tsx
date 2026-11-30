// The "You made this pack" choice of the install and join dialogs (desktop: Preview.tsx; Studio's Test tab names the
// same profile): Play your profile first, Update your profile from the pack when its mods differ from the version shown
// (a copy of the profile and a save backup first), Install a copy anyway second. See ./own.ts.
import type { OwnPack } from "../api/commands";
import { useT } from "../i18n";
import { Button } from "../ui";
import { ownDiffLines, ownSummary } from "./own";

/** What the dialog says: whose profile, how it compares with the version shown, and why not a copy. */
export function OwnPackBody({ own, version, hint }: { own: OwnPack; version: string; hint?: string | null }) {
  const t = useT();
  const lines = ownDiffLines(own);
  return (
    <div className="kcr-own" data-testid="crucible-own">
      <p className="kcr-p" data-testid="crucible-own-lead"><strong>{t("crucible.own.title")}</strong> {t("crucible.own.lead", { name: own.profileName })}</p>
      <p className={"kcr-p" + (lines.length ? " k-tone-warn" : " k-muted")} data-testid="crucible-own-summary">{ownSummary(own, version)}</p>
      {lines.length > 0 && <ul className="kcr-findings" data-testid="crucible-own-differs">{lines.map((x, i) => <li key={i}>{x}</li>)}</ul>}
      {lines.length > 0 && <p className="k-hint" data-testid="crucible-own-backup">{t("crucible.own.updateTip")}</p>}
      {hint && <p className="k-hint" data-testid="crucible-own-block">{hint}</p>}
    </div>
  );
}

/** The footer's buttons, the first choice last (primary): Install a copy anyway, Update your profile (when it differs),
 *  Play your profile. `block`: why Play can't go now (the game running, no game); `updateBlock`: why the update can't
 *  (the game running: its saves and mods are in use; the backend refuses it too). */
export function OwnPackButtons({ own, busy, block, updateBlock = null, onPlay, onUpdate, onCopy }: {
  own: OwnPack; busy: "play" | "update" | null; block: string | null; updateBlock?: string | null; onPlay: () => void; onUpdate: (() => void) | null; onCopy: () => void;
}) {
  const t = useT();
  return (
    <>
      <Button onClick={onCopy} disabled={!!busy} title={t("crucible.own.copyTip")} data-testid="crucible-own-copy">{t("crucible.own.copy")}</Button>
      {own.differs.length > 0 && onUpdate && (
        <Button loading={busy === "update"} disabled={!!busy || !!updateBlock} onClick={onUpdate} title={updateBlock ?? t("crucible.own.updateTip")} data-testid="crucible-own-update">{t("crucible.own.update")}</Button>
      )}
      <Button variant="primary" loading={busy === "play"} disabled={!!busy || !!block} onClick={onPlay} title={block ?? t("crucible.own.playTip", { name: own.profileName })}
        data-testid="crucible-own-play">{t("crucible.own.play")}</Button>
    </>
  );
}
