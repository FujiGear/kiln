/* SPDX-License-Identifier: MIT
 * kiln.markers.map v1 (kiln-markers.dll, game client only, since dev.32; GitHub issue 154): the markers kiln.markers put
 * on the game's world map at the last client step, read only, for the map's hit test (Kiln.Map: which marker is under
 * the cursor of a click). A separate table: kiln.markers v1 is unchanged.
 *
 * rows(): the rows admitted to the MAP surface at the last client world step (local and received, best first), with the
 * position the map shows each at (a followed marker's position at that step). Each row names its publisher's namespace
 * (a managed mod's id) and its key. Rows not on the map (another surface only, no room, a capability off) are not listed.
 * The list is cleared when the client world stops. Any thread (a copy under a lock).
 *
 * Results: KILN_ERR_INVALID_ARGUMENT for a null count, or rows with capacity > 0 and rows[0].size smaller than v1 (the
 * caller's stride). Otherwise KILN_OK: *count = the rows there are, min(capacity, *count) of them written at stride
 * rows[0].size, *step = the client step they are of (0 = none yet). KILN_ERR_UNAVAILABLE on a dedicated server. */
#ifndef KILN_MARKERS_MAP_H
#define KILN_MARKERS_MAP_H
#include "../kiln_api.h"
#ifdef __cplusplus
extern "C" {
#endif

#define KILN_MARKERS_MAP_SERVICE "kiln.markers.map"
#define KILN_MARKERS_MAP_VERSION 1u
#define KILN_MARKERS_MAP_ROWS_MAX 1024u

typedef struct KilnMarkerMapRow {
    uint32_t size;      /* the caller sets rows[0].size to its stride (>= sizeof v1); written rows keep the caller's size */
    uint32_t source;    /* KILN_MARKER_LOCAL (0) or KILN_MARKER_RECEIVED (3), kiln_markers.h */
    uint32_t icon_type; /* the map icon (a catalog id) */
    uint32_t reserved;
    KilnVec3 position;  /* metres, where the map shows it at that step */
    char owner[65];     /* the publisher's namespace, NUL-terminated (a managed mod: its mod id) */
    char key[65];       /* the marker's key, NUL-terminated */
    uint8_t pad[6];
} KilnMarkerMapRow; /* 176 bytes */

typedef struct KilnMarkersMapApi {
    KilnServiceHeader header; /* { sizeof(KilnMarkersMapApi), KILN_MARKERS_MAP_VERSION } */
    KilnResult(KILN_CALL* rows)(KilnMarkerMapRow* rows, uint32_t capacity, uint32_t* count, uint64_t* step);
} KilnMarkersMapApi;

#ifdef __cplusplus
}
static_assert(sizeof(KilnMarkerMapRow) == 176 && offsetof(KilnMarkerMapRow, position) == 16 &&
                  offsetof(KilnMarkerMapRow, owner) == 40 && offsetof(KilnMarkerMapRow, key) == 105,
              "KilnMarkerMapRow v1 layout");
static_assert(sizeof(KilnMarkersMapApi) == 16 && offsetof(KilnMarkersMapApi, rows) == 8, "KilnMarkersMapApi v1 layout");
#endif
#endif
