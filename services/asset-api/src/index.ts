// SPDX-License-Identifier: MIT
// The Worker's entry: only the default export. workerd takes every named export of the main module for an entrypoint
// (a string constant there stops the runtime: "Incorrect type for map entry"), so the API and its helpers live in
// ./api.ts, which the tests import.
import { handle, type CacheLike, type Ctx, type Env } from "./api";

export default {
  fetch(req: Request, env: Env, ctx: Ctx): Promise<Response> {
    const cache = (globalThis as unknown as { caches?: { default?: CacheLike } }).caches?.default ?? null;
    return handle(req, env, ctx, cache);
  },
};
