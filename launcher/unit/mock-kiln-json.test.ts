// The browser mock's kiln.json (src/api/mock.ts) reads as the backend's would: its text and its values agree, and the
// text a fresh install shows holds the shipped default, top-level "policy": "ask" (kiln.json's "verified-only" opt-out
// lives in the client or server section since 0.2.0-dev.32.6; a top-level one reads as ask).
import { expect, test } from "bun:test";
import type { ConfigDocument } from "../src/api/commands";
import { mockInvoke } from "../src/api/mock";

test("the mock's fresh kiln.json text says policy ask, as its values do", async () => {
  const doc = await mockInvoke<ConfigDocument>("config_kiln_read", { gameId: "client-steam" });
  const text = JSON.parse(doc.text) as Record<string, unknown>;
  expect(text.policy).toBe("ask");
  expect((doc.values as Record<string, unknown>).policy).toBe("ask");
  expect(doc.text).not.toContain("verified-only");
});
