/* SPDX-License-Identifier: MIT
 * Kiln's way in for Greeneye mods (since 0.2.0-dev.32.17; docs/kiln/engines/greeneye.md "Reaching Kiln from a Greeneye
 * mod"). kiln-greeneye.dll, the Kiln plugin that runs unmodified Greeneye Loader mods, exports kiln_greeneye_bridge.
 * A Greeneye mod that wants a Kiln service (kiln.render's GPU frame clock, say) calls it with its own GreeneyeHost's
 * token and gets the Kiln API and a Kiln owner of its own: "greeneye:<mod id>", the mod's Gate sub-owner, so
 * owner-scoped calls (render textures, world faces, ...) are the mod's and end with it. Under Greeneye's own loader
 * there is no kiln-greeneye.dll: the lookup finds nothing and the mod keeps its own path. Nothing of GreeneyeHost
 * changes (it stays Greeneye Loader's API 2).
 *
 *   HMODULE kg = GetModuleHandleA(KILN_GREENEYE_DLL);
 *   KilnGreeneyeBridgeFn bridge = kg ? (KilnGreeneyeBridgeFn)GetProcAddress(kg, KILN_GREENEYE_BRIDGE_EXPORT) : NULL;
 *   KilnGreeneyeBridge kiln = {sizeof kiln};
 *   if (bridge && bridge(host->token, &kiln) == KILN_OK) {
 *       const KilnRenderApi* render = (const KilnRenderApi*)kiln.api->service(
 *           (KilnStr){KILN_RENDER_SERVICE, sizeof KILN_RENDER_SERVICE - 1}, 8);  // v8: gpu_frames
 *       ...
 *   }
 *
 * The token is the `token` of the GreeneyeHost kiln-greeneye handed the calling mod (any of its generations under hot
 * reload; they all name the same mod); anything else is refused. Any thread, from GreeneyeModStart on. What it returns
 * stays valid for the life of the process: kiln-greeneye is never unloaded and the owner lives as long as the plugin.
 */
#ifndef KILN_GREENEYE_H
#define KILN_GREENEYE_H

#include "kiln_api.h"

#ifdef __cplusplus
extern "C" {
#endif

#define KILN_GREENEYE_BRIDGE_VERSION 1u                     /* KilnGreeneyeBridge.version of this header */
#define KILN_GREENEYE_BRIDGE_EXPORT "kiln_greeneye_bridge"  /* the export's name in kiln-greeneye.dll */
#define KILN_GREENEYE_DLL "kiln-greeneye.dll"               /* the plugin's module name (GetModuleHandleA) */

/* What kiln_greeneye_bridge fills. Later versions append fields: a caller sets size to the struct it knows, the plugin
 * writes no byte past it. */
typedef struct KilnGreeneyeBridge {
    uint32_t size;      /* set by the caller to sizeof(KilnGreeneyeBridge); on KILN_OK, the bytes the plugin filled */
    uint32_t version;   /* KILN_GREENEYE_BRIDGE_VERSION of the plugin that filled it */
    const KilnApi* api; /* the Kiln API: KilnApi.service finds every Kiln service; the same table Kiln's plugins get */
    KilnOwner owner;    /* the mod's own Kiln owner, "greeneye:<mod id>" (its Gate sub-owner); never 0 on KILN_OK */
} KilnGreeneyeBridge;   /* 24 bytes */

/* kiln_greeneye_bridge(token, out):
 *   KILN_OK: out filled (version, api, owner; size set to what was filled).
 *   KILN_ERR_INVALID_ARGUMENT: out NULL, out->size smaller than this struct, or token NULL.
 *   KILN_ERR_NOT_FOUND: token is not one kiln-greeneye handed a mod.
 *   KILN_ERR_UNAVAILABLE: kiln-greeneye could not make the mod's owner (a core without owners).
 * On an error with a usable out, api and owner are left 0. */
typedef KilnResult(KILN_CALL* KilnGreeneyeBridgeFn)(const void* token, KilnGreeneyeBridge* out);

#ifdef __cplusplus
}
static_assert(offsetof(KilnGreeneyeBridge, api) == 8 && offsetof(KilnGreeneyeBridge, owner) == 16 &&
                  sizeof(KilnGreeneyeBridge) == 24,
              "KilnGreeneyeBridge is 24 bytes");
#endif

#endif /* KILN_GREENEYE_H */
