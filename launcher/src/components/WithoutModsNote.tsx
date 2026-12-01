// (0.2.0-dev.32.8, idle-dataloss) What a start without Kiln's mods does to a modded world, said where a player picks one
// (Play's "Just once" Vanilla and Without mods, the Deck's Play once, the unverified-build question): the game has no
// template for a block or item a mod added, drops it as the world loads and makes that final when it saves. The launcher
// backs the saves up before every such start (kiln_manage::launch::without_mods); the game's own question (No) cannot.
import { useT, type TFunction } from "../i18n";

/** The two sentences: what is deleted, and where the launcher's backup is. */
export function withoutModsLines(t: TFunction): string[] {
  return [t("gameStart.withoutModsLoss"), t("gameStart.withoutModsBackup")];
}

/** The note as one paragraph (`className`: the host's text style, e.g. `deck-note`, `k-hint`). */
export function WithoutModsNote({ className }: { className?: string }) {
  const t = useT();
  return <p className={className} data-testid="without-mods-note">{withoutModsLines(t).join(" ")}</p>;
}
