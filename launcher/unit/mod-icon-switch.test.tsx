// A mod's icon as its on/off switch in the main list and the load order (shell/modIcons.tsx IconSwitch; owner 12-01 on
// HadToRegister's ask: the flame column is gone): a switch named by the mod, its state in aria-checked and in a mark of its
// own shape, "Turn off" / "Turn on" on hover and focus, a click or Space / Enter asking for the other state.
//   bun test unit/mod-icon-switch.test.tsx
import { expect, test } from "bun:test";
import { QueryClient, QueryClientProvider } from "@tanstack/react-query";
import { renderToString } from "react-dom/server";
import { EMBLEMS, IconSwitch, iconSwitchProps } from "../src/shell/modIcons";
import { t } from "../src/i18n";

const html = (on: boolean, extra: { disabled?: boolean; title?: string } = {}) => renderToString(
  <QueryClientProvider client={new QueryClient()}>
    <IconSwitch kind="kiln" entry={null} on={on} name="Bigger Stacks" onChange={() => {}} {...extra} />
  </QueryClientProvider>);

test("the icon is a switch named by the mod: on is checked, lit and says Turn off", () => {
  const h = html(true);
  const button = h.match(/<button[^>]*>/)![0];
  expect(button).toContain('role="switch"');
  expect(button).toContain('aria-checked="true"');
  expect(button).toContain('aria-label="Bigger Stacks"');
  expect(button).toContain('class="k-mod-switch on"');
  expect(button).toContain('title="Turn off Bigger Stacks"');
  expect(h).toContain(`src="${EMBLEMS.kiln}"`);  // the mod's picture inside it
  expect(h).toContain('class="k-mod-switch-mark"');
});

test("off is unchecked, greyed (its own class and mark) and says Turn on; a reason replaces the words", () => {
  const button = html(false).match(/<button[^>]*>/)![0];
  expect(button).toContain('aria-checked="false"');
  expect(button).toContain('class="k-mod-switch off"');
  expect(button).toContain('title="Turn on Bigger Stacks"');
  const locked = html(false, { disabled: true, title: "Load a profile in Settings to switch mods" }).match(/<button[^>]*>/)![0];
  expect(locked).toContain("disabled");
  expect(locked).toContain('title="Load a profile in Settings to switch mods"');
});

test("a click (and a button's Space / Enter) asks for the other state, once", () => {
  const asked: boolean[] = [];
  iconSwitchProps({ on: true, name: "A", onChange: (v) => asked.push(v), t }).onClick();
  iconSwitchProps({ on: false, name: "A", onChange: (v) => asked.push(v), t }).onClick();
  expect(asked).toEqual([false, true]);
  expect(iconSwitchProps({ on: true, name: "A", onChange: () => {}, t }).type).toBe("button");
});
