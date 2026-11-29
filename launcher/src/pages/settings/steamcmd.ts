// Settings > Game & Kiln > SteamCMD (0.2.0-dev.31.31): the SteamCMD that installs and updates the dedicated servers,
// the launcher's own setting (settings.json steamcmdPath; the backend checks it, never runs it, when it is saved:
// kiln_manage::server::steamcmd::check_program). A server or its web panel (Kilnwarden) shows it, never changes it.
import { t } from "../../i18n";

/** What the row says under its name now: the program in use, or steamcmd from PATH. */
export function steamcmdNow(path: string | null | undefined): string {
  const p = path?.trim();
  return `${t("settings.rows.steamcmd")} ${p ? t("settings.games.steamcmdUses", { path: p }) : t("settings.games.steamcmdPath")}`;
}

/** The value a save sends: null clears the setting (steamcmd on PATH again). */
export function steamcmdValue(text: string): string | null {
  const p = text.trim();
  return p ? p : null;
}
