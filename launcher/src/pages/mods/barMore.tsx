// The main list's More button while bar links are in its menu (HadToRegister 12-02): its name and tooltip say which
// ("More: Engines, Catalog"), a small ember dot sits on it, and when a link newly goes into the menu it pulses twice in the
// ember accent, then keeps the dot. Nothing extra while every link is on the bar; under prefers-reduced-motion the dot
// without the pulse. Both are drawn over the button (absolute), so the bar's fit (MainList useBarFit) measures the same.
import { MoreHorizontal } from "lucide-react";
import { useCallback, useEffect, useRef, useState } from "react";
import { currentLocale, type TFunction } from "../../i18n";

/** The More button's name (its tooltip and its menu's name too): the plain one with every link on the bar, else
 *  "More: …" naming the links in the menu, in the bar's order. */
export function moreLabel(t: TFunction, inMenu: readonly string[]): string {
  if (!inMenu.length) return t("mods.list.moreActions");
  return t("mods.list.moreLinks", { links: new Intl.ListFormat(currentLocale(), { style: "short", type: "unit" }).format(inMenu) });
}

/** Follows the bar, one call per painted bar (`links`: the bar's links, `inMenu`: those in the menu), and says when the
 *  button pulses: a link is in the menu that was not at the last call. Not at the first call (the bar as it opened), not
 *  when links only came back to the bar or nothing changed, not when the bar's links themselves changed (the list's mods
 *  or the Nexus catalog came in: Check for updates shows with the first mod, so opening Play can push Catalog in), and
 *  never under reduced motion. */
export function overflowWatch(): (links: readonly string[], inMenu: readonly string[], reducedMotion: boolean) => boolean {
  let last: { links: string; inMenu: readonly string[] } | null = null;
  return (links, inMenu, reducedMotion) => {
    const before = last;
    last = { links: links.join("\n"), inMenu: [...inMenu] };
    return !reducedMotion && before !== null && before.links === last.links && inMenu.some((l) => !before.inMenu.includes(l));
  };
}

const MOTION = "(prefers-reduced-motion: reduce)";
const reducedMotion = () => typeof window !== "undefined" && !!window.matchMedia?.(MOTION).matches;

export interface MorePulse {
  /** Each pulse's own number: a new one starts the animation again. */
  n: number;
  /** One plays now. */
  on: boolean;
}

/** The pulse for the bar's `links` and those of them `inMenu` now. The bar fits itself one step per render before the
 *  frame is painted, and a link that just appeared can sit in the menu for one of those steps, so the bar is read once at
 *  the next frame: a step nobody saw, or a resize that changes nothing, does not pulse. */
export function useMorePulse(links: readonly string[], inMenu: readonly string[]): { pulse: MorePulse; done: () => void } {
  const all = links.join("\n"), key = inMenu.join("\n");
  const watch = useRef<ReturnType<typeof overflowWatch> | null>(null);
  const [pulse, setPulse] = useState<MorePulse>({ n: 0, on: false });
  useEffect(() => {
    const frame = requestAnimationFrame(() => {
      watch.current ??= overflowWatch();
      if (watch.current(all ? all.split("\n") : [], key ? key.split("\n") : [], reducedMotion())) setPulse((p) => ({ n: p.n + 1, on: true }));
      // every link back on the bar takes a pulse still playing with it (its end never comes)
      else if (!key) setPulse((p) => (p.on ? { ...p, on: false } : p));
    });
    return () => cancelAnimationFrame(frame);
  }, [all, key]);
  const done = useCallback(() => setPulse((p) => (p.on ? { ...p, on: false } : p)), []);
  // reduced motion turned on while a pulse plays: the CSS stops it (no end event comes), so it ends here, or turning
  // motion back on would play it again
  useEffect(() => {
    const q = typeof window === "undefined" ? undefined : window.matchMedia?.(MOTION);
    if (!q?.addEventListener) return;
    const changed = () => { if (q.matches) done(); };
    q.addEventListener("change", changed);
    return () => q.removeEventListener("change", changed);
  }, [done]);
  return { pulse, done };
}

/** The More button's icon: the dots; with links in the menu, the ember dot, and the pulse while one plays. */
export function MoreIcon({ inMenu, pulse, onPulseEnd }: { inMenu: number; pulse: MorePulse; onPulseEnd?: () => void }) {
  return (
    <>
      <MoreHorizontal />
      {inMenu > 0 && <span className="k-more-dot" aria-hidden="true" />}
      {inMenu > 0 && pulse.on && <span key={pulse.n} className="k-more-pulse" aria-hidden="true" onAnimationEnd={onPulseEnd} />}
    </>
  );
}
