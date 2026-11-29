/* SPDX-License-Identifier: MIT
 * kiln.map v1 (kiln-core, client only, GitHub issue 154): the game's world map as this client draws it, read only.
 * Guide: docs/kiln/services/map.md; evidence: docs/re/map.md "The map screen" (client 26430625, static only).
 *
 * view(): the map's view of the last completed game UI frame. The game draws its world map (the M screen, and the map
 * tab of the in-game menu) as one scope "mapScaled" whose rectangle is the whole world, 0..world_width metres east (x)
 * and 0..world_depth metres north (z, up the screen), inside a frame "MapCenteringFrame" that is where the map shows
 * (clip). Kiln reads both rectangles (the layout of the frame before, in the game's UI units), the zoom and the map's size
 * in metres, and the UI system's viewport and pixels per unit. Nothing is written, no game function is called.
 *
 * Conversions (what Kiln.Map does with the numbers): a UI point (ux, uy) is the world point
 *   x = (ux - map_x) / map_width * world_width,  z = (1 - (uy - map_y) / map_height) * world_depth,
 * a client pixel is ux = (px - viewport_x * k) / (pixels_per_unit * k) with k = client size / (viewport size + 2 *
 * viewport origin) (the slot mapping of kiln.ui.inventory, kiln_ui_inventory.h). A point is on the map when it is inside
 * the clip rectangle (KILN_MAP_VIEW_CLIP) and inside the world.
 *
 * Threads: view() any thread (a copy under a lock). The capture runs on the game's UI thread. The game's own map keeps
 * working whatever happens here: a read that faults or a value out of range drops that frame's view (flags 0).
 * Capability: the core's row "kiln.map" (this table) and the sigdb feature "map.view" (the hooks; "map.view.clip" for
 * the clip rectangle). Without map.view: KILN_ERR_UNAVAILABLE. A dedicated server: KILN_ERR_UNAVAILABLE.
 */
#ifndef KILN_MAP_H
#define KILN_MAP_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_MAP_SERVICE "kiln.map"
#define KILN_MAP_VERSION 1u

/* KilnMapView.flags */
enum {
    KILN_MAP_VIEW_OPEN = 1u,   /* the game drew its world map in that UI frame: map_*, world_*, zoom are set */
    KILN_MAP_VIEW_CLIP = 2u,   /* clip_* hold where the map shows (feature map.view.clip) */
    KILN_MAP_VIEW_PIXELS = 4u, /* viewport_* and pixels_per_unit are usable: UI units map to pixels */
    KILN_MAP_VIEW_CURSOR = 8u, /* cursor_x, cursor_z: the game's own mouse cursor on the map, world metres */
};

typedef struct KilnMapView {
    uint32_t size;       /* set by the caller to sizeof(KilnMapView) */
    uint32_t flags;      /* KILN_MAP_VIEW_* of that frame; 0: the map was not drawn (closed) or no frame yet */
    uint64_t frame;      /* the game UI frame (KilnUiScreen.frame) of the view; 0 = none published yet */
    uint64_t session;    /* the client session of that frame (kiln.client's client_session) */
    uint64_t capture_ms; /* GetTickCount64 when that frame was published */
    uint64_t age_ms;     /* how old it is at this call */
    float map_x, map_y, map_width, map_height;     /* the whole world on the map: UI units */
    float clip_x, clip_y, clip_width, clip_height; /* where the map shows: UI units (KILN_MAP_VIEW_CLIP) */
    float world_width, world_depth;                /* metres the map covers along x and z */
    float zoom;                                    /* UI units per metre (the game's zoom) */
    float cursor_x, cursor_z;                      /* world metres (KILN_MAP_VIEW_CURSOR) */
    float viewport_x, viewport_y, viewport_width, viewport_height; /* pixels (KILN_MAP_VIEW_PIXELS) */
    float pixels_per_unit;
    float canvas_width, canvas_height; /* the UI canvas, units */
    uint32_t hud_screen;               /* the HUD screen of that frame (4 the in-game menu's map tab, 5 the M map) */
    uint32_t reserved;                 /* 0 */
} KilnMapView; /* 128 bytes */

typedef struct KilnMapApi {
    KilnServiceHeader header; /* { sizeof(KilnMapApi), KILN_MAP_VERSION } */
    /* The view of the last completed UI frame (out->size set first). KILN_OK also when the map is closed (flags 0).
     * KILN_ERR_INVALID_ARGUMENT: out null or out->size too small. KILN_ERR_UNAVAILABLE: a server, feature map.view off,
     * the layout is not the measured one, or the hooks could not be installed (kiln.log says why). The first call
     * installs the hooks. Any thread. */
    KilnResult(KILN_CALL* view)(KilnMapView* out);
} KilnMapApi;

#ifdef __cplusplus
}
static_assert(sizeof(KilnMapView) == 128, "KilnMapView v1 is 128 bytes");
static_assert(offsetof(KilnMapView, map_x) == 40 && offsetof(KilnMapView, world_width) == 72 &&
                  offsetof(KilnMapView, viewport_x) == 92 && offsetof(KilnMapView, hud_screen) == 120,
              "KilnMapView v1 layout");
static_assert(sizeof(KilnMapApi) == 16 && offsetof(KilnMapApi, view) == 8, "KilnMapApi v1 layout");
#endif
#endif
