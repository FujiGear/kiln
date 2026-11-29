// components/SupportKiln.tsx: About's "Support Kiln" line. It says Kiln is free and open source, and its one button
// opens Kiln's Ko-fi page in the browser through the launcher's own external-link command (app_open_url).
import { afterEach, beforeEach, expect, spyOn, test } from "bun:test";
import { Children, createElement, isValidElement, type ReactElement, type ReactNode } from "react";
import { renderToStaticMarkup } from "react-dom/server";
import * as api from "../src/api/commands";
import { KOFI_PAGE, SupportKiln } from "../src/components/SupportKiln";
import { setLanguage } from "../src/i18n";
import en from "../src/i18n/en.json" with { type: "json" };

type Element = ReactElement<Record<string, any>>;
beforeEach(() => setLanguage("en"));
afterEach(() => setLanguage("en"));

function elements(node: ReactNode): Element[] {
  return Children.toArray(node).flatMap((child) => isValidElement(child)
    ? [child as Element, ...elements((child as Element).props.children)] : []);
}

/** The element tree SupportKiln returns (the hooks need a render), whose button keeps the real click handler. */
function tree(): Element[] {
  let found: Element[] = [];
  function Probe() {
    found = elements(SupportKiln());
    return null;
  }
  renderToStaticMarkup(createElement(Probe));
  return found;
}

test("the line is the one short sentence and a Support Kiln button", () => {
  const markup = renderToStaticMarkup(createElement(SupportKiln));
  expect(markup).toContain("Kiln is free and open source. If it helps you, you can support its development on Ko-fi.");
  expect(markup).toContain('data-testid="support-kiln-link"');
  expect(markup).toContain(">Support Kiln</button>");
  // a quiet line: not a dialog, not a status, no second link
  expect(markup).not.toContain("role=");
  expect(markup.match(/<button/g)).toHaveLength(1);
});

test("the button opens the Ko-fi page through the launcher's open-external command", async () => {
  const open = spyOn(api, "appOpenUrl").mockResolvedValue(null);
  try {
    const button = tree().find((e) => e.props["data-testid"] === "support-kiln-link")!;
    expect(button.props.title).toBe("https://ko-fi.com/frostdev_ops");
    button.props.onClick();
    expect(open).toHaveBeenCalledTimes(1);
    expect(open).toHaveBeenCalledWith("https://ko-fi.com/frostdev_ops");
    expect(KOFI_PAGE).toBe("https://ko-fi.com/frostdev_ops");
  } finally {
    open.mockRestore();
  }
});

test("a failed open is reported, not thrown", async () => {
  const open = spyOn(api, "appOpenUrl").mockRejectedValue({ code: "internal", message: "no browser" });
  try {
    const button = tree().find((e) => e.props["data-testid"] === "support-kiln-link")!;
    expect(() => button.props.onClick()).not.toThrow();
    await Promise.resolve();
    expect(open).toHaveBeenCalledWith(KOFI_PAGE);
  } finally {
    open.mockRestore();
  }
});

test("the words come from en.json, so every language file can translate them", () => {
  const about = (en as unknown as { about: Record<string, string> }).about;
  expect(about.supportKiln).toBe("Support Kiln");
  expect(about.supportText).toContain("free and open source");
  expect(about.supportText).not.toContain("http");
});
