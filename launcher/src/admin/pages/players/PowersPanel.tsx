// A player's admin powers (Kiln.Admin powers_get / powers_set, docs/kiln/launcher/admin-protocol.md "Powers"): God,
// Stamina, Mana, No fall damage and the Heal aura, each a switch; "Heal now" (heal). Every power ends when the player
// leaves. Kilnwarden only (owner 11-29): B6 mounts this in the Players page's session view for the Kilnwarden host.
import { useAdminCall, useAdminQuery, useHasOp } from "../../../api/admin";
import { useT } from "../../../i18n";
import { Button, Field, Toggle, toastError, toastOk } from "../../ui";

/** powers_get / powers_set's answer. */
export interface AdminPowers {
  entity: number;
  name: string;
  god: boolean;
  stamina: boolean;
  mana: boolean;
  noFall: boolean;
  aura: boolean;
}

type Power = "god" | "stamina" | "mana" | "noFall" | "aura";
const POWERS: Power[] = ["god", "stamina", "mana", "noFall", "aura"];

export function PowersPanel({ entity, name }: { entity: number; name: string }) {
  const t = useT();
  const has = useHasOp("powers_get");
  const q = useAdminQuery<AdminPowers>("powers_get", { entity }, { enabled: has, staleTime: 2_000 });
  const set = useAdminCall<AdminPowers, { entity: number } & Partial<Record<Power, boolean>>>("powers_set", { invalidates: ["powers_get", "players"] });
  const heal = useAdminCall<{ healed: number }, { entity: number }>("heal", { invalidates: ["players"] });
  if (!has) return <p className="k-hint">{t("admin.powers.noOp")}</p>;
  const p = q.data;
  const flip = (k: Power, on: boolean) =>
    set.mutate({ entity, [k]: on }, { onError: (e) => toastError(e, t("admin.powers.failed", { name })) });
  return (
    <Field label={t("admin.powers.title")} hint={t("admin.powers.endsOnLeave")}>
      <div className="ka-powers" role="group" aria-label={t("admin.powers.title")}>
        {POWERS.map((k) => (
          <Toggle key={k} checked={!!p?.[k]} disabled={!p || set.isPending} onChange={(on) => flip(k, on)}
            label={t(`admin.powers.${k}`)} hint={t(`admin.powers.${k}Hint`)} />
        ))}
        <Button size="s" disabled={heal.isPending}
          onClick={() => heal.mutate({ entity }, { onSuccess: () => toastOk(t("admin.powers.healed", { name })), onError: (e) => toastError(e) })}>
          {t("admin.powers.healNow")}
        </Button>
      </div>
    </Field>
  );
}
