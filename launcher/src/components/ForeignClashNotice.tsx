// Two other mods on the same game code (0.2.0-dev.32.12): the Mods page's warning about any two non-Kiln mods whose
// patches met at the last game start (kiln_manage::foreign_overlap, foreign_clashes). Warns only; "Switch <mod> off" is
// the Mods list's own switch, for a side the profile has on.
import { useQuery } from "@tanstack/react-query";
import * as api from "../api/commands";
import { GAME_POLL_MS, usePoll } from "../api/hooks";
import { useT } from "../i18n";
import type { useMods } from "../shell/useMods";
import { clashLines } from "../shell/foreignClash";
import { Banner, Button, fmtAgo } from "../ui";
import { DeckButton } from "../deck/ui";

export function ForeignClashNotice({ game, mods, deck = false }: { game: api.GameInstall | null; mods: ReturnType<typeof useMods>; deck?: boolean }) {
  const t = useT();
  const pid = mods.profileId;
  const query = useQuery({
    queryKey: ["foreign_clashes", game?.id, pid, mods.profile?.generation],
    queryFn: () => api.foreignClashes(pid!, game!.id), enabled: !!game && !!pid && mods.installed, refetchInterval: usePoll(GAME_POLL_MS),
  });
  const lines = clashLines(query.data, mods.rows);
  if (!lines.length) return null;
  const off = (kind: api.ModKind, id: string) => {
    const row = mods.rows.find((r) => r.kind === kind && r.id === id);
    if (row) mods.toggle(row, false);
  };
  return (
    <div style={{ flexShrink: 0, overflowWrap: "anywhere" }} data-foreign-clash>
      <Banner tone="warn" title={t("foreignClashNotice.title", { count: lines.length })} fold={`foreign-clash:${lines.map((l) => l.key).join(",")}`}>
        <div className="k-stack" style={{ gap: 6 }}>
          {lines.map((l) => (
            <div key={l.key} className="k-stack" style={{ gap: 4 }}>
              <span>{l.text}</span>
              {l.off.length > 0 && (
                <div className="k-row" style={{ gap: 6, flexWrap: "wrap" }}>
                  {l.off.map((m) => {
                    const label = t("foreignClashNotice.switchOff", { name: m.name });
                    return deck
                      ? <DeckButton key={`${m.kind}/${m.id}`} id={`foreign-clash-off-${m.kind}-${m.id}`} onClick={() => off(m.kind, m.id)}>{label}</DeckButton>
                      : <Button key={`${m.kind}/${m.id}`} size="s" onClick={() => off(m.kind, m.id)}>{label}</Button>;
                  })}
                </div>
              )}
            </div>
          ))}
          <span className="k-hint">
            {t("foreignClashNotice.fix")}{query.data?.session ? ` ${t("foreignClashNotice.lastStart", { when: fmtAgo(query.data.session) })}` : ""}
          </span>
        </div>
      </Banner>
    </div>
  );
}
