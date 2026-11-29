// toKilnError (src/api/shared.ts): what a toast shows for a rejection. The admin pages' checks call
// toastError({ message: "…" }) (77 places): that text, never "[object Object]".   bun test unit/kiln-error.test.ts
import { expect, test } from "bun:test";
import { toKilnError } from "../src/api/shared";

test("a rejection as a KilnError: a KilnError as it is, an Error's message, a { message } object's text", () => {
  expect(toKilnError({ code: "op_failed", message: "no such entry" })).toEqual({ code: "op_failed", message: "no such entry" });
  expect(toKilnError(new Error("boom"))).toEqual({ code: "internal", message: "boom" });
  expect(toKilnError({ message: "Give a number" })).toEqual({ code: "internal", message: "Give a number" });
  expect(toKilnError("plain text")).toEqual({ code: "internal", message: "plain text" });
  // an object without a text message stays what it was
  expect(toKilnError({ message: 3 }).message).toBe("[object Object]");
});
