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
 *
 * v2 (0.2.0-dev.32.11, GitHub issue 178; check header.size before calling state or request): the map's screen state
 * and a small control: close the map with the game's own close, open it, switch the in-game menu's tab. Evidence:
 * docs/re/map.md "Closing, opening and the menu's tabs" (clients 26430625, 27054636, 27063612, 27093864; static only).
 *   - One game menu draws the map key's map (HUD screen Map: KILN_MAP_SCREEN_STANDALONE) and the in-game menu's map tab
 *     (any other tabbed HUD screen on its map tab: KILN_MAP_SCREEN_MENU_TAB). Its tabs: KILN_MAP_TAB_*.
 *   - CLOSE answers the menu's own close decision for one UI frame, as Escape does: the game then runs its own close
 *     (the menu's state, its sound, the fade, the return to the screen before or to the game, the menu's state reset).
 *     Only in a frame that draws the map and while no mouse button is held (a held press's release goes to the map as
 *     without Kiln; waits KILN_MAP_INPUT_WAIT_MS at most, then INPUT_HELD). From that decision until the menu is gone
 *     and the game left the menu's HUD screen (for its InGame HUD or the screen the menu returns to; KILN_MAP_FRAMES UI
 *     frames at most), the state carries KILN_MAP_STATE_KILN_CLOSING: Kiln.Map's press listener keeps every new mouse
 *     press (and its release) from the game, so nothing clicks the fading map and no press carries into the game's own
 *     controls.
 *   - OPEN asks with toggleHudScreen, the call every game UI path makes (HUD Map for STANDALONE; the in-game menu on its
 *     map tab for MENU_TAB), from the game's InGame HUD; while the in-game menu is up on another tab it switches the tab;
 *     any other game screen: BUSY.
 *   - SWITCH_TAB makes the tab switch the game's own tab keys make, at the menu's tab read: that frame draws the tab.
 *   - CENTER (map-178-center) calls the map's own focus, the function the game's map calls to show a marker: from
 *     Kiln's link inside the map's own frame (MapCanvasDraw), with the point in the map's metres. The game then glides
 *     its view there (about 650 ms) and keeps it on the map (the position is first clamped to the map's edges). With a
 *     zoom_step Kiln also makes the writes the map's own zoom buttons make (the step index, step mode, the zoom's
 *     animation from the current zoom). Only in a frame that draws the map.
 *     Zoom steps are Kiln's: 0 is the widest view (the map's smallest scale), zoom_steps - 1 the closest; Kiln orders the
 *     game's steps by their scale, so a build that lists them the other way round gives the same answer.
 * Staleness: a request names the client session and the screen (KilnMapState.generation: it moves when the map starts
 * showing, the menu opens, the HUD screen type or the session changes); 0 = whatever shows when Kiln acts. Another
 * screen or session when Kiln acts: the request ends STALE_* and nothing happens.
 * Availability: sigdb features map.close, map.tabs, map.open, map.center and map.zoom, each with its measured-build
 * qualification (an unmeasured build stays off), kiln.types' keen::HudScreenType names, kiln.ui's screen; state's
 * ops/flags/reason say what is missing.
 *
 * The game's own marker under the cursor (0.2.0-dev.32.12, lane ge-map-bits; KilnMapView grew to 168 bytes, a caller's
 * 128-byte v1 struct still works): in each UI frame the map's own hit test picks the marker its tooltip names, the
 * entry the game's map then shows its hover card for (the map screen's tooltip entry, map/screen.tooltip). A mid at the
 * hover-card function entry (ui/MapHoverRead, rcx = the live map screen) copies the entry's numbers through fault-safe
 * reads; no game pointer survives until publication after the frame, and a changed client session discards the copy.
 * Its numbers: position with height (32.32 fixed point), marker type, marker id and its name's loca
 * tag (markers/entry.*, map/entry.loca). Nothing is written and no game function is called. Only the mouse's: with a
 * controller the game names another entry (no hover). A Kiln marker the game shows is also a list entry: Kiln.Map tells
 * it apart by Kiln's own rows (kiln.markers.map). Sigdb feature map.hover, qualified per build; KILN_MAP_STATE_HOVER.
 *
 * v3 (0.2.0-dev.32.13, lane gel-native-map; check header.size before calling fog .. zoom_steps): the explored map (the
 * game's fog of war) and the map's zoom steps. Guided by Worst Map (GreeneyeDS, worst-map-mod-enshrouded, MIT). Evidence:
 * docs/re/creative-mode-146.md Part 3 section 1, docs/re/map.md "The explored map" (clients 26430625, 27054636,
 * 27063612, 27093864; static only).
 *   - The explored map is the client world's FogOfWar (ECS system data): one byte a texel (0 unexplored .. 255 explored;
 *     the game paints soft edges), texel_metres a side, in tiles of tile_texels x tile_texels; column = x / texel_metres,
 *     row = (world_depth - z) / texel_metres (row 0 is the north edge, as the map shows it). The game paints it round the
 *     local player at each client step (FogDiscover, range = FogOfWarDiscovery.discoveryRange, a diameter) and saves it
 *     with the character: it is the player's progress, kept on this client. There is no server copy: a dedicated server
 *     has no fog, and no server decides what a client has explored.
 *   - fog_reveal() paints one disc with the game's own FogDiscover, called from Kiln's link on it (the game's thread
 *     and object, after the game's own call of that step; one reveal a client step, so the game uploads few tiles a
 *     frame): the game marks the tiles for its upload and saves them with the character. A larger area is several
 *     reveals. A reveal cannot be undone (the game has no un-explore). Every reveal is logged with its owner.
 *   - fog_range() scales the discovery range the game passes at each step (the newest owner's scale wins; 1 or retiring
 *     the owner gives the game's own back). Painted tiles stay painted.
 *   - zoom_steps() gives the map more (or other) zoom steps than the game's: the map's view has room for
 *     zoom_steps_room scales; Kiln writes a window of the list into it and slides the window by one when the map's step
 *     index reaches the window's first or last step and the list has more, moving the index with it so the zoom stays
 *     (Worst Map's sliding window). Scales are the game's own unit (the zoom is scale x the map's fit scale; the
 *     game's own steps on the measured builds are 16, 8, 4, 2). The newest owner's list wins; an empty list or retiring
 *     the owner gives the game's steps back at the next frame that draws the map.
 * Availability: sigdb features map.fog (fog, fog_read), map.fog.reveal (fog_reveal, fog_range) and map.zoom
 * (zoom_steps), each with its measured-build qualification; fog()'s flags and reason say what is missing.
 */
#ifndef KILN_MAP_H
#define KILN_MAP_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_MAP_SERVICE "kiln.map"
#define KILN_MAP_VERSION 3u

/* KilnMapView.flags */
enum {
    KILN_MAP_VIEW_OPEN = 1u,   /* the game drew its world map in that UI frame: map_*, world_*, zoom are set */
    KILN_MAP_VIEW_CLIP = 2u,   /* clip_* hold where the map shows (feature map.view.clip) */
    KILN_MAP_VIEW_PIXELS = 4u, /* viewport_* and pixels_per_unit are usable: UI units map to pixels */
    KILN_MAP_VIEW_CURSOR = 8u, /* cursor_x, cursor_z: the game's own mouse cursor on the map, world metres */
    KILN_MAP_VIEW_HOVER = 16u, /* hover_*: the game's own marker its map tooltip names in that frame (0.2.0-dev.32.12;
                                  only set for a caller struct of at least KILN_MAP_VIEW_HOVER_SIZE bytes) */
};

#define KILN_MAP_VIEW_V1_SIZE 128u    /* the v1 struct: view() takes any size from this one up */
#define KILN_MAP_VIEW_HOVER_SIZE 168u /* with the hover fields (0.2.0-dev.32.12) */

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
    /* ---- since 0.2.0-dev.32.12 (KILN_MAP_VIEW_HOVER): the game's own map entry under the mouse cursor ---- */
    double hover_x, hover_y, hover_z;  /* its world position, metres, as the game's list entry keeps it (32.32 fixed
                                          point); hover_y is the height the game keeps for it, 0 or less where it keeps
                                          none (a waypoint, a ping) */
    uint32_t hover_type;               /* its marker type: the map icon (Kiln.Markers' catalog id, MarkerIcon) */
    uint32_t hover_marker;             /* its marker id (FNV-1a-32 of MapMarker.markerId), 0 for none */
    uint32_t hover_name;               /* its name's loca tag (the LocaTagComponent's tag id), 0 for none */
    uint32_t hover_reserved;           /* 0 */
} KilnMapView; /* 168 bytes (v1: 128) */

/* ---- v2 ---- */
#define KILN_MAP_REASON 160u          /* bytes of a reason, with its NUL */
#define KILN_MAP_REQUESTS 8u          /* requests open at once (every owner together) */
#define KILN_MAP_FRAMES 120u          /* UI frames a request may wait for the game to act or show it */
#define KILN_MAP_INPUT_WAIT_MS 5000u  /* CLOSE waits this long at most for the mouse buttons to be up */

/* KilnMapState.screen, KilnMapRequest.screen (OPEN) */
enum {
    KILN_MAP_SCREEN_NONE = 0u,
    KILN_MAP_SCREEN_STANDALONE = 1u, /* the map key's map (HUD screen Map) */
    KILN_MAP_SCREEN_MENU_TAB = 2u,   /* the in-game menu on its map tab */
};

/* KilnMapState.tab, KilnMapRequest.tab: the in-game menu's tabs (Kiln's ids; each build's own numbers are sigdb's) */
enum {
    KILN_MAP_TAB_NONE = 0u, /* no tabbed menu shows */
    KILN_MAP_TAB_MAP = 1u,
    KILN_MAP_TAB_JOURNAL = 2u,
    KILN_MAP_TAB_CRAFTING = 3u,
    KILN_MAP_TAB_INVENTORY = 4u,
    KILN_MAP_TAB_CHARACTER = 5u,
    KILN_MAP_TAB_SKILLS = 6u,
    KILN_MAP_TAB_SOCIAL = 7u, /* read only: SWITCH_TAB to it is refused (the game offers it only in some sessions) */
    KILN_MAP_TAB_OTHER = 8u,  /* a tab this build has that Kiln does not name */
};

/* KilnMapState.flags */
enum {
    KILN_MAP_STATE_OPEN = 1u,         /* the last UI frame drew the map */
    KILN_MAP_STATE_MENU = 2u,         /* the last UI frame drew the game's tabbed menu (tab is set) */
    KILN_MAP_STATE_CLOSING = 4u,      /* the menu decided to close (Escape, its tab key, or Kiln's CLOSE) and fades */
    KILN_MAP_STATE_KILN_CLOSING = 8u, /* Kiln's CLOSE runs: mouse presses are kept from the game until it ends (never
                                         once no UI frame came for 2 s) */
    KILN_MAP_STATE_IN_GAME = 16u,     /* the game's InGame HUD shows (no screen over the game) */
    KILN_MAP_STATE_ZOOM = 32u,        /* this build's zoom steps are read (feature map.zoom): zoom_step and zoom_steps
                                         while the map shows, and CENTER takes a zoom_step */
    KILN_MAP_STATE_HOVER = 64u,       /* this build's map hover is read (feature map.hover, 0.2.0-dev.32.12): view()
                                         sets KILN_MAP_VIEW_HOVER while the cursor is on one of the game's markers */
};

/* KilnMapRequest.op; KilnMapState.ops has bit (1u << op) for each op this build takes */
enum { KILN_MAP_OP_CLOSE = 1u, KILN_MAP_OP_OPEN = 2u, KILN_MAP_OP_SWITCH_TAB = 3u, KILN_MAP_OP_CENTER = 4u };

/* KilnMapResult.status */
enum { KILN_MAP_DONE = 1u, KILN_MAP_REFUSED = 2u };

/* KilnMapResult.why (REFUSED; 0 for DONE) */
enum {
    KILN_MAP_WHY_NONE = 0u,
    KILN_MAP_WHY_UNAVAILABLE = 1u,   /* the operation went unavailable (a fault turned it off) */
    KILN_MAP_WHY_NOT_OPEN = 2u,      /* CLOSE, SWITCH_TAB: the map (the menu) does not show */
    KILN_MAP_WHY_STALE_SCREEN = 3u,  /* another screen shows than the one the request named */
    KILN_MAP_WHY_STALE_SESSION = 4u, /* the client session changed (another world, back to the main menu) */
    KILN_MAP_WHY_BUSY = 5u,          /* OPEN: another game screen is up (a chest, a dialogue, the pause menu...) */
    KILN_MAP_WHY_INPUT_HELD = 6u,    /* CLOSE: a mouse button stayed down for KILN_MAP_INPUT_WAIT_MS */
    KILN_MAP_WHY_NOT_SEEN = 7u,      /* the game did not show it (or reach the point Kiln acts at) in KILN_MAP_FRAMES */
    KILN_MAP_WHY_CLOSING = 8u,       /* SWITCH_TAB: the menu is closing */
    KILN_MAP_WHY_NOT_IN_GAME = 9u,   /* no world's HUD: the main menu, loading, the HUD hidden */
};

typedef struct KilnMapState {
    uint32_t size;       /* set by the caller to sizeof(KilnMapState) */
    uint32_t flags;      /* KILN_MAP_STATE_* of the last completed UI frame */
    uint64_t frame;      /* that UI frame (KilnUiScreen.frame); 0 = none yet */
    uint64_t session;    /* its client session (kiln.client's client_session) */
    uint64_t generation; /* its screen (above); 0 = none yet */
    uint32_t screen;     /* KILN_MAP_SCREEN_* while the map shows, else NONE */
    uint32_t tab;        /* KILN_MAP_TAB_* while the tabbed menu shows, else NONE */
    uint32_t ops;        /* bit (1u << KILN_MAP_OP_*) of each operation request() takes on this build */
    uint32_t pending;    /* requests not ended */
    char reason[KILN_MAP_REASON]; /* why an operation's bit (or KILN_MAP_STATE_ZOOM, _HOVER) is missing ("" when none is);
                                     UTF-8, NUL-terminated */
    int32_t zoom_step;   /* the map's zoom step in that frame (Kiln's: 0 the widest view .. zoom_steps - 1 the closest);
                            -1 when it does not show or the steps are not read (KILN_MAP_STATE_ZOOM) */
    uint32_t zoom_steps; /* how many zoom steps the map has (0 as for zoom_step -1) */
} KilnMapState; /* 216 bytes */

typedef struct KilnMapRequest {
    uint32_t size;       /* sizeof(KilnMapRequest) */
    uint32_t op;         /* KILN_MAP_OP_* */
    uint64_t session;    /* the client session it is for; 0 = the one when Kiln acts */
    uint64_t generation; /* CLOSE, SWITCH_TAB: the screen it is for (KilnMapState.generation); 0 = what shows then */
    uint32_t screen;     /* OPEN: KILN_MAP_SCREEN_STANDALONE or KILN_MAP_SCREEN_MENU_TAB */
    uint32_t tab;        /* SWITCH_TAB: KILN_MAP_TAB_MAP .. KILN_MAP_TAB_SKILLS */
    double x, z;         /* CENTER: the world position, metres (x east, z north; finite; clamped to the map) */
    int32_t zoom_step;   /* CENTER: Kiln's zoom step (0 the widest .. zoom_steps - 1; higher: the closest), -1 keep */
    uint32_t reserved;   /* 0 */
} KilnMapRequest; /* 56 bytes */

typedef struct KilnMapResult {
    uint32_t size;    /* sizeof(KilnMapResult) */
    uint32_t op;      /* KILN_MAP_OP_* */
    uint64_t id;      /* request()'s *id */
    uint32_t status;  /* KILN_MAP_DONE or KILN_MAP_REFUSED */
    uint32_t why;     /* KILN_MAP_WHY_* (REFUSED) */
    uint64_t frame;   /* the UI frame it ended in */
    char reason[KILN_MAP_REASON]; /* DONE: what happened; REFUSED: why. UTF-8, NUL-terminated */
} KilnMapResult; /* 192 bytes */

/* The end of a request: once, on the game's main thread after the UI frame that ended it. `result` is borrowed. */
typedef void(KILN_CALL* KilnMapDoneFn)(const KilnMapResult* result, void* user);

/* ---- v3 ---- */
#define KILN_MAP_OP_REVEAL 5u              /* fog_reveal's results (KilnMapResult.op); never a request() op or an ops bit */
#define KILN_MAP_REVEALS 256u             /* reveals open at once (every owner together) */
#define KILN_MAP_REVEAL_RADIUS_MAX 512.0  /* metres: one disc, one call of the game's discover */
#define KILN_MAP_REVEAL_WAIT_MS 10000u    /* a reveal waits this long at most for the game's discover to run */
#define KILN_MAP_ZOOM_STEPS_MAX 32u        /* scales one zoom_steps() list may hold */
#define KILN_MAP_FOG_RANGE_MIN 0.0625f     /* fog_range's scale bounds */
#define KILN_MAP_FOG_RANGE_MAX 64.0f

/* KilnMapResult.why for fog_reveal (REFUSED), with UNAVAILABLE, STALE_SESSION and NOT_SEEN above */
enum { KILN_MAP_WHY_NO_FOG = 10u /* no explored map: no client world (the main menu, loading) */ };

/* KilnMapFog.flags */
enum {
    KILN_MAP_FOG_READ = 1u,    /* feature map.fog: fog_read() reads the mask */
    KILN_MAP_FOG_REVEAL = 2u,  /* feature map.fog.reveal: fog_reveal() and fog_range() work */
    KILN_MAP_FOG_PRESENT = 4u, /* the client world has its explored map now: texel_metres .. tile_texels are set */
    KILN_MAP_FOG_ZOOM_STEPS = 8u, /* feature map.zoom: zoom_steps() works */
};

typedef struct KilnMapFog {
    uint32_t size;          /* set by the caller to sizeof(KilnMapFog) */
    uint32_t flags;         /* KILN_MAP_FOG_* */
    uint64_t session;       /* the client session the mask is of (kiln.client's client_session); 0 = none */
    float texel_metres;     /* metres a texel's side (KILN_MAP_FOG_PRESENT) */
    float world_depth;      /* metres the map covers north: row 0 is the edge at z = world_depth */
    uint32_t width, height; /* texels east (columns) and south (rows) */
    uint32_t tile_texels;   /* texels a tile's side: the game paints, uploads and saves whole tiles */
    float range_scale;      /* fog_range's scale in force (1 = the game's own range) */
    uint32_t reveals_pending; /* fog_reveal() requests not ended */
    uint32_t zoom_steps_room; /* scales the map's view has room for (map.zoom; 0 unknown) */
    char reason[KILN_MAP_REASON]; /* why a flag is missing ("" when none is); UTF-8, NUL-terminated */
} KilnMapFog; /* 208 bytes */

typedef struct KilnMapReveal {
    uint32_t size;     /* sizeof(KilnMapReveal) */
    uint32_t reserved; /* 0 */
    uint64_t session;  /* the client session it is for; 0 = the one when Kiln acts */
    double x, z;       /* the disc's centre: world metres (x east, z north; finite) */
    double radius;     /* metres: > 0 and <= KILN_MAP_REVEAL_RADIUS_MAX */
} KilnMapReveal; /* 40 bytes */

/* Unrounded world extent of the explored map, not its padded texel allocation. */
typedef struct KilnMapFogExtent {
    uint32_t size, reserved;
    uint64_t session;
    float world_width, world_depth;
} KilnMapFogExtent;

typedef struct KilnMapApi {
    KilnServiceHeader header; /* { sizeof(KilnMapApi), KILN_MAP_VERSION } */
    /* The view of the last completed UI frame (out->size set first). KILN_OK also when the map is closed (flags 0).
     * Writes sizeof(KilnMapView) bytes when out->size is at least that, else v1's KILN_MAP_VIEW_V1_SIZE without
     * KILN_MAP_VIEW_HOVER (0.2.0-dev.32.12), and that size into out->size (a larger caller struct keeps its tail).
     * KILN_ERR_INVALID_ARGUMENT: out null or out->size below KILN_MAP_VIEW_V1_SIZE. KILN_ERR_UNAVAILABLE: a server, feature map.view off,
     * the layout is not the measured one, or the hooks could not be installed (kiln.log says why). The first call (of
     * view, state or request) checks the sites and patches nothing; the hooks go in on kiln.ui's next post-frame UI
     * tick (until then: KILN_OK, no frame). Any thread. */
    KilnResult(KILN_CALL* view)(KilnMapView* out);

    /* ---- v2 (0.2.0-dev.32.11): check header.size >= offsetof(KilnMapApi, request) + sizeof(void*) ---- */
    /* The screen state of the last completed UI frame and what request() takes here (out->size set first; the first
     * use as view()'s; while the hooks wait for the tick, ops are the planned ones and requests queue). KILN_OK also
     * when nothing shows. INVALID_ARGUMENT: out null or smaller than this KilnMapState (216 bytes since the zoom
     * fields). UNAVAILABLE: a server, map.view off (out->reason says why when out is big enough). Any thread. */
    KilnResult(KILN_CALL* state)(KilnMapState* out);
    /* Asks for `req` (above). OK: *id (never 0) and done(user) comes once (none when `owner` is retired first: its open
     * requests end without a call and Kiln does nothing more for them). INVALID_ARGUMENT: owner 0, req/done/id null,
     * req->size too small, an unknown op, screen or tab. UNAVAILABLE: a server, or `op` is not available on this build
     * (state's ops/reason). WRONG_THREAD: not the game's main thread (the thread of its UI frames). BUFFER_TOO_SMALL:
     * KILN_MAP_REQUESTS are open. REVOKED: a retired owner. CENTER: INVALID_ARGUMENT for a non-finite x or z or a
     * zoom_step below -1; UNAVAILABLE for a zoom_step where the zoom steps are not read (KILN_MAP_STATE_ZOOM). Every
     * answer but OK leaves *id 0 and never calls done. The screen's checks are made when Kiln acts, in a UI frame: done
     * says what happened. */
    KilnResult(KILN_CALL* request)(KilnOwner owner, const KilnMapRequest* req, KilnMapDoneFn done, void* user,
                                   uint64_t* id);

    /* ---- v3 (0.2.0-dev.32.13): check header.size >= offsetof(KilnMapApi, zoom_steps) + sizeof(void*) ---- */
    /* The explored map as the last UI frame saw it, and what this build takes (out->size set first; the first use as
     * view()'s). KILN_OK also without a client world (flags without KILN_MAP_FOG_PRESENT). INVALID_ARGUMENT: out null or
     * smaller than KilnMapFog. UNAVAILABLE: a server, map.view off (out->reason says why). Any thread. */
    KilnResult(KILN_CALL* fog)(KilnMapFog* out);
    /* Copies the texels of columns [column, column + width) and rows [row, row + height) (fog()'s grid) into out, one
     * byte a texel, row by row `stride` bytes apart; texels outside the grid read 0. OK: the bytes of this moment.
     * INVALID_ARGUMENT: out null, width or height 0 or above 4096, stride < width. UNAVAILABLE: a server or map.fog off.
     * NOT_FOUND: no explored map now (no client world). WRONG_THREAD: not the game's main thread. INTERNAL: the read
     * faulted (map.fog goes off for the session; kiln.log says why). */
    KilnResult(KILN_CALL* fog_read)(uint32_t column, uint32_t row, uint32_t width, uint32_t height, uint8_t* out,
                                    uint32_t stride);
    /* Reveals the disc `req` names on the explored map: the player's progress, saved with the character (above). OK:
     * *id (never 0) and done(user) comes once on the main thread after the UI frame that ended it (DONE once the
     * game painted the disc; REFUSED with why NO_FOG, STALE_SESSION, NOT_SEEN or UNAVAILABLE), none when `owner` is
     * retired first. INVALID_ARGUMENT: owner 0, req/done/id null, req->size too small, a non-finite centre, a radius
     * <= 0 or above KILN_MAP_REVEAL_RADIUS_MAX. UNAVAILABLE: a server or map.fog.reveal off. WRONG_THREAD: not the
     * game's main thread. BUFFER_TOO_SMALL: KILN_MAP_REVEALS are open. REVOKED: a retired owner. */
    KilnResult(KILN_CALL* fog_reveal)(KilnOwner owner, const KilnMapReveal* req, KilnMapDoneFn done, void* user,
                                      uint64_t* id);
    /* Scales the discovery range the game paints round the local player at each step by `scale` (in
     * [KILN_MAP_FOG_RANGE_MIN, KILN_MAP_FOG_RANGE_MAX]); 1 drops the owner's scale. The newest owner's scale wins; a
     * retired owner's goes. INVALID_ARGUMENT: owner 0, a scale out of range or not finite. UNAVAILABLE: a server or
     * map.fog.reveal off. REVOKED: a retired owner. Any thread. */
    KilnResult(KILN_CALL* fog_range)(KilnOwner owner, float scale);
    /* The map's zoom steps (above): `scales` in the order the zoom goes, from the widest view (the smallest scale) to the
     * closest; count 0 drops the owner's list. The newest owner's list wins; written at the next frame that draws the
     * map. INVALID_ARGUMENT: owner 0, count 1 or above KILN_MAP_ZOOM_STEPS_MAX, scales null with count > 0, a scale not
     * finite or <= 0, scales not rising. UNAVAILABLE: a server or map.zoom off. REVOKED: a retired owner. Any thread. */
    KilnResult(KILN_CALL* zoom_steps)(KilnOwner owner, const float* scales, uint32_t count);

    /* v3 optional tail (since 0.2.0-dev.32.13): header.size must cover this member. Shared map/markers cache
     * invalidation, guided by Worst Map (GreeneyeDS, MIT). request 0: query readiness, 1: request a rebuild of every
     * map drawn in the next UI frame. Requests coalesce; no game pointer or memory is reached by this call. The UI
     * hook writes the qualified build's named dirty byte on the live map-state argument before the original rebuild.
     * Any thread. INVALID_ARGUMENT: request > 1. UNAVAILABLE: server, map.view or map.markers.refresh unavailable,
     * its UI hook still pending, or a guarded write faulted (the capability row and kiln.log say why). */
    KilnResult(KILN_CALL* invalidate_markers)(uint32_t request);
    /* Optional tail (0.2.0-dev.32.23): current OS pointer projected through the last map frame.
     * Any thread. No game memory is read. Requires map.view and a fresh (<=120 ms), open, session-matching
     * view with pixel mapping, and the game window in front. Outside the world/known clip, closed/stale view,
     * or no pointer/window: NOT_FOUND; server/map.view unavailable: UNAVAILABLE. Null outputs: INVALID_ARGUMENT.
     * Outputs are untouched on failure. Check header.size before use. */
    KilnResult(KILN_CALL* cursor)(double* x, double* z);
    /* Optional tail (0.2.0-dev.32.23): unrounded FogOfWar float2 extent, captured with fog() under map.fog's
     * measured-build gate. Any thread. INVALID_ARGUMENT: null/short output. UNAVAILABLE: server/map.fog off.
     * NOT_FOUND: no current-session extent yet. Failure leaves output untouched; larger structs retain their tail. */
    KilnResult(KILN_CALL* fog_extent)(KilnMapFogExtent* out);
} KilnMapApi;

#ifdef __cplusplus
}
static_assert(sizeof(KilnMapView) == KILN_MAP_VIEW_HOVER_SIZE && offsetof(KilnMapView, hover_x) == KILN_MAP_VIEW_V1_SIZE &&
                  offsetof(KilnMapView, hover_type) == 152 && offsetof(KilnMapView, hover_name) == 160,
              "KilnMapView: v1's 128 bytes, then the hover fields (0.2.0-dev.32.12)");
static_assert(offsetof(KilnMapView, map_x) == 40 && offsetof(KilnMapView, world_width) == 72 &&
                  offsetof(KilnMapView, viewport_x) == 92 && offsetof(KilnMapView, hud_screen) == 120,
              "KilnMapView v1 layout");
static_assert(offsetof(KilnMapApi, view) == 8, "KilnMapApi v1 layout");
static_assert(offsetof(KilnMapApi, state) == 16 && offsetof(KilnMapApi, request) == 24, "KilnMapApi v2 layout");
static_assert(sizeof(KilnMapApi) == 96 && offsetof(KilnMapApi, cursor) == 80 && offsetof(KilnMapApi, fog_extent) == 88 && offsetof(KilnMapApi, invalidate_markers) == 72 &&
                  offsetof(KilnMapApi, fog) == 32 && offsetof(KilnMapApi, fog_read) == 40 &&
                  offsetof(KilnMapApi, fog_reveal) == 48 && offsetof(KilnMapApi, fog_range) == 56 &&
                  offsetof(KilnMapApi, zoom_steps) == 64,
              "KilnMapApi v3 layout");
static_assert(sizeof(KilnMapFog) == 208 && offsetof(KilnMapFog, texel_metres) == 16 && offsetof(KilnMapFog, width) == 24 &&
                  offsetof(KilnMapFog, range_scale) == 36 && offsetof(KilnMapFog, reason) == 48,
              "KilnMapFog v3 layout");
static_assert(sizeof(KilnMapReveal) == 40 && offsetof(KilnMapReveal, x) == 16 && offsetof(KilnMapReveal, radius) == 32,
              "KilnMapReveal v3 layout");
static_assert(sizeof(KilnMapState) == 216 && offsetof(KilnMapState, generation) == 24 &&
                  offsetof(KilnMapState, screen) == 32 && offsetof(KilnMapState, reason) == 48 &&
                  offsetof(KilnMapState, zoom_step) == 208,
              "KilnMapState v2 layout");
static_assert(sizeof(KilnMapRequest) == 56 && offsetof(KilnMapRequest, x) == 32 && offsetof(KilnMapRequest, zoom_step) == 48,
              "KilnMapRequest v2 layout");
static_assert(sizeof(KilnMapResult) == 192 && offsetof(KilnMapResult, frame) == 24 && offsetof(KilnMapResult, reason) == 32,
              "KilnMapResult v2 layout");
#endif
#endif
