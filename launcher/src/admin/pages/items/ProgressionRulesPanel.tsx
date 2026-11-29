// Progression settings (Kiln.Admin progression_rules_get / progression_rules_set): the level cap and skill points per
// level (the balance registry; at the next restart) and what skill unlocks cost (normal, half, free; at once, as a
// Kiln.Rules rule for everyone). Kilnwarden only (owner 11-29): its host mounts it.
import { useAdminCall, useAdminQuery } from "../../../api/admin";
import { useHostOp } from "../../catalog";
import { useT } from "../../../i18n";
import { Choice, Stepper } from "../../pick/controls";
import { Field, toastError } from "../../ui";
import { AppliesBadge } from "./ItemEditsPanel";

/** progression_rules_get / progression_rules_set's answer. */
export interface ProgressionRules {
  levelCap: number | null;
  skillPointsPerLevel: number | null;
  skillCost: 1 | 0.5 | 0;
  running: { levelCap: number; skillPointsPerLevel: number } | null;
  skillCostNote: string;
}

type Args = { levelCap?: number | null; skillPointsPerLevel?: number | null; skillCost?: 1 | 0.5 | 0 };

export function ProgressionRulesPanel() {
  const t = useT();
  const has = useHostOp("progression_rules_get");
  // a moderator's session lists progression_rules_get, not progression_rules_set: the settings are shown, not changed
  const canSet = useHostOp("progression_rules_set");
  const q = useAdminQuery<ProgressionRules>("progression_rules_get", {}, { enabled: has });
  const set = useAdminCall<ProgressionRules, Args>("progression_rules_set", { invalidates: ["progression_rules_get"] });
  if (!has) return <p className="k-hint">{t("admin.progressionRules.noOp")}</p>;
  const r = q.data;
  const send = (a: Args) => set.mutate(a, { onError: (e) => toastError(e) });
  return (
    <div className="ka-progression-rules">
      <Field label={t("admin.progressionRules.levelCap")} badges={<AppliesBadge applies="restart" />}
        hint={r?.running ? t("admin.progressionRules.running", { n: r.running.levelCap }) : undefined}>
        <Stepper label={t("admin.progressionRules.levelCap")} value={r?.levelCap ?? null} nullable integer min={1} max={1000} start={r?.running?.levelCap} placeholder={t("admin.progressionRules.games")} disabled={!canSet} onCommit={(n) => send({ levelCap: n })} />
      </Field>
      <Field label={t("admin.progressionRules.points")} badges={<AppliesBadge applies="restart" />}
        hint={r?.running ? t("admin.progressionRules.running", { n: r.running.skillPointsPerLevel }) : undefined}>
        <Stepper label={t("admin.progressionRules.points")} value={r?.skillPointsPerLevel ?? null} nullable integer min={0} max={100} start={r?.running?.skillPointsPerLevel} placeholder={t("admin.progressionRules.games")} disabled={!canSet} onCommit={(n) => send({ skillPointsPerLevel: n })} />
      </Field>
      <Field label={t("admin.progressionRules.skillCost")} badges={<AppliesBadge applies="now" />} hint={t("admin.progressionRules.skillCostHint")}>
        <Choice aria-label={t("admin.progressionRules.skillCost")} value={String(r?.skillCost ?? 1)} disabled={!canSet}
          onChange={(v) => send({ skillCost: Number(v) as 1 | 0.5 | 0 })}
          options={[{ value: "1", label: t("admin.progressionRules.normal") }, { value: "0.5", label: t("admin.progressionRules.half") }, { value: "0", label: t("admin.progressionRules.free") }]} />
      </Field>
    </div>
  );
}
