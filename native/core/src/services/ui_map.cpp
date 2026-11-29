// SPDX-License-Identifier: MIT
// gate: binder localMap (the game's world map as this client draws it, read in each UI frame: the client-owned kind
// localMap, schema/registry/localMap.json; DESIGN 8.1 G15)
// kiln.map v1 (abi/services/kiln_map.h; GitHub issue 154): the game's world map as this client draws it, read in each UI
// frame. Plain C++ over Env (ui_values_internal.h), so native/core/tests/ui_map_test.cpp builds it against fakes.
// Evidence: docs/re/map.md "The map screen"; definitions: sigdb/symbols/client.d/map-view.json (client 26430625).
//
//   raw link on ui/GameUiFrame at priority 90   begins this thread's map collector, calls the rest of the chain once
//                                                (kiln.ui publishes its screen in there; the game builds its UI), then
//                                                publishes what the frame drew: open with the numbers, or closed;
//   mid ui/MapCenteringOpen                     right after the map menu opened "MapCenteringFrame" (rsp +
//                                                map/centering.scope is the scope object on the stack, its node at
//                                                + ui/scope.node): that node's rectangle is where the map shows (feature
//                                                map.view.clip);
//   raw link on ui/MapCanvasDraw                void(UiScope* scope, const MapViewBlock* view), called once per frame
//                                                with the "mapScaled" scope the game just sized to the whole world: its
//                                                node's rectangle (the frame before's layout, UI units), the view's
//                                                zoom, size and cursor.
// Only values are copied. A read that faults or a value out of range drops that frame's view; nothing is written to the
// game and no game function is called, so the game's own map is never in danger. Threads: the links run on the game's
// UI thread; view() on any thread (a copy under a mutex).
#include <cmath>
#include <cstring>
#include <mutex>

#include "ui_values_internal.h"

namespace kiln::uivalues {
namespace {

constexpr const char* kClipRow = "map.view.clip";

struct MapLayout {
    int64_t scope_node = 0, node_rect = 0, zoom = 0, size = 0, cursor = 0, centering_scope = 0;
    int64_t frame_arg = 0, viewport = 0, ppu = 0, canvas_w = 0, canvas_h = 0;
    bool clip = false;
};
MapLayout g_ml;  // written by install_map only, before any link that reads it goes in

using FrameFn = void (*)(void*, void*);
using DrawFn = void (*)(void*, const void*);
FrameFn g_map_frame_next = nullptr;
DrawFn g_map_draw_next = nullptr;

struct MapCollect {
    bool drawn = false, ok = false, clip = false, cursor = false;
    float rect[4] = {}, clip_rect[4] = {};
    float zoom = 0, width = 0, depth = 0, cursor_x = 0, cursor_z = 0;
};
thread_local MapCollect* t_map = nullptr;

std::mutex& map_mu() {
    static std::mutex* m = new std::mutex;  // never destroyed: the UI thread may publish while the process ends
    return *m;
}
KilnMapView g_map_latest{};  // under map_mu

bool finite_all(const float* v, int n) {
    for (int i = 0; i < n; ++i)
        if (!std::isfinite(v[i])) return false;
    return true;
}
bool in_range(float v, float lo, float hi) { return std::isfinite(v) && v >= lo && v <= hi; }

bool node_rect_of(uintptr_t scope, float out[4]) {
    uintptr_t node = 0;
    if (!scope || !game_read(scope + static_cast<uintptr_t>(g_ml.scope_node), &node) || !node) return false;
    if (!env().read(out, node + static_cast<uintptr_t>(g_ml.node_rect), sizeof(float) * 4)) return false;
    return finite_all(out, 4) && out[2] > 0 && out[3] > 0 && in_range(out[0], -1e6f, 1e6f) &&
           in_range(out[1], -1e6f, 1e6f) && out[2] < 1e7f && out[3] < 1e7f;
}

// The scope object itself is in the map menu's frame at rsp + map/centering.scope (`lea rcx, [rsp+d8]` before
// UiScopeOpen, which fills it: [0] the parent node, + ui/scope.node the frame's own node), as MapCanvasDraw's argument is
// the address of mapScaled's: so its address goes to node_rect_of, nothing is read from that slot first.
void KILN_CALL on_centering(KilnRegisters* r, void*) {
    MapCollect* c = t_map;
    if (!c || !r || !r->rsp) return;
    float rect[4];
    c->clip = node_rect_of(r->rsp + static_cast<uintptr_t>(g_ml.centering_scope), rect);
    if (c->clip) std::memcpy(c->clip_rect, rect, sizeof rect);
}

void hk_map_draw(void* scope, const void* view) {
    if (MapCollect* c = t_map; c && !c->drawn) {
        c->drawn = true;
        const uintptr_t v = reinterpret_cast<uintptr_t>(view);
        float size[2] = {}, cursor[2] = {};
        float zoom = 0;
        c->ok = v && node_rect_of(reinterpret_cast<uintptr_t>(scope), c->rect) &&
                game_read(v + static_cast<uintptr_t>(g_ml.zoom), &zoom) &&
                env().read(size, v + static_cast<uintptr_t>(g_ml.size), sizeof size) && in_range(zoom, 1e-6f, 1e4f) &&
                in_range(size[0], 100.0f, 1e6f) && in_range(size[1], 100.0f, 1e6f);
        if (c->ok) {
            c->zoom = zoom;
            c->width = size[0];
            c->depth = size[1];
            // the game's own world point under its mouse cursor (MapCanvas 0xc36497): x, depth - y
            c->cursor = env().read(cursor, v + static_cast<uintptr_t>(g_ml.cursor), sizeof cursor) &&
                        finite_all(cursor, 2);
            if (c->cursor) {
                c->cursor_x = cursor[0];
                c->cursor_z = size[1] - cursor[1];
            }
        }
    }
    g_map_draw_next(scope, view);
}

void publish_map(const MapCollect& c, uintptr_t sys10) {
    KilnMapView v{};
    v.size = sizeof v;
    KilnUiScreen screen{};
    if (env().screen && env().screen(&screen)) {
        v.frame = screen.frame;
        v.hud_screen = screen.hud_screen;
    }
    ClientNow now{};
    if (env().client && env().client(&now)) v.session = now.session;
    v.capture_ms = env().tick_ms ? env().tick_ms() : 0;
    if (c.drawn && c.ok) {
        v.flags = KILN_MAP_VIEW_OPEN;
        v.map_x = c.rect[0], v.map_y = c.rect[1], v.map_width = c.rect[2], v.map_height = c.rect[3];
        v.world_width = c.width, v.world_depth = c.depth, v.zoom = c.zoom;
        if (c.clip) {
            v.flags |= KILN_MAP_VIEW_CLIP;
            v.clip_x = c.clip_rect[0], v.clip_y = c.clip_rect[1], v.clip_width = c.clip_rect[2],
            v.clip_height = c.clip_rect[3];
        }
        if (c.cursor) {
            v.flags |= KILN_MAP_VIEW_CURSOR;
            v.cursor_x = c.cursor_x, v.cursor_z = c.cursor_z;
        }
        // the UI system's mapping (the slots' read, ui_values_slots.cpp)
        const uintptr_t sys = sys10 - static_cast<uintptr_t>(g_ml.frame_arg);
        float vp[4] = {};
        float ppu = 0, cw = 0, ch = 0;
        if (sys10 && env().read(vp, sys + static_cast<uintptr_t>(g_ml.viewport), sizeof vp) &&
            game_read(sys + static_cast<uintptr_t>(g_ml.ppu), &ppu) &&
            game_read(sys + static_cast<uintptr_t>(g_ml.canvas_w), &cw) &&
            game_read(sys + static_cast<uintptr_t>(g_ml.canvas_h), &ch) && in_range(ppu, 0.05f, 50.0f) &&
            in_range(cw, 100.0f, 100000.0f) && in_range(ch, 100.0f, 100000.0f) && in_range(vp[2], 1.0f, 65536.0f) &&
            in_range(vp[3], 1.0f, 65536.0f) && in_range(vp[0], -65536.0f, 65536.0f) &&
            in_range(vp[1], -65536.0f, 65536.0f)) {
            v.flags |= KILN_MAP_VIEW_PIXELS;
            v.viewport_x = vp[0], v.viewport_y = vp[1], v.viewport_width = vp[2], v.viewport_height = vp[3];
            v.pixels_per_unit = ppu, v.canvas_width = cw, v.canvas_height = ch;
        }
    }
    std::lock_guard lk(map_mu());
    g_map_latest = v;
}

void hk_map_frame(void* sys10, void* p2) {
    if (t_map) {  // a frame inside a frame (not seen): not collected on its own
        g_map_frame_next(sys10, p2);
        return;
    }
    MapCollect c;
    t_map = &c;
    g_map_frame_next(sys10, p2);
    t_map = nullptr;
    publish_map(c, reinterpret_cast<uintptr_t>(sys10));
}

bool install_map(uint32_t list) {
    if (list != kListMap) return false;
    MapLayout l;
    uintptr_t frame = 0, draw = 0, centering = 0;
    const char* missing = nullptr;
    struct Need { const char* name; int64_t* out; };
    const Need consts[] = {{"ui/scope.node", &l.scope_node},   {"ui/node.rect", &l.node_rect},
                           {"map/view.zoom", &l.zoom},         {"map/view.size", &l.size},
                           {"map/view.cursor", &l.cursor},     {"ui/sys.frame_arg", &l.frame_arg},
                           {"ui/sys.viewport", &l.viewport},   {"ui/sys.px_per_unit", &l.ppu},
                           {"ui/sys.canvas_w", &l.canvas_w},   {"ui/sys.canvas_h", &l.canvas_h}};
    if (!env().symbol || !env().constant) missing = "sigdb";
    else if (!env().symbol("ui/GameUiFrame", &frame)) missing = "ui/GameUiFrame";
    else if (!env().symbol("ui/MapCanvasDraw", &draw)) missing = "ui/MapCanvasDraw";
    for (const Need& n : consts)
        if (!missing && !env().constant(n.name, n.out)) missing = n.name;
    if (missing) {
        logf(KILN_LOG_ERROR, "kiln.map: %s did not resolve on this build: no map view (the game's map is untouched)", missing);
        return false;
    }
    // what the reads rely on: small offsets into a scope, a node, the view block, the UI system
    auto small = [](int64_t v, int64_t hi) { return v >= 0 && v <= hi; };
    if (!small(l.scope_node, 0x40) || !small(l.node_rect, 0x1000) || !small(l.zoom, 0x1000) || !small(l.size, 0x1000) ||
        !small(l.cursor, 0x1000) || !small(l.frame_arg, 0x10000) || !small(l.viewport, 0x10000) ||
        !small(l.ppu, 0x10000) || !small(l.canvas_w, 0x10000) || !small(l.canvas_h, 0x10000)) {
        logf(KILN_LOG_ERROR, "kiln.map: the map view's constants look wrong on this build: no map view");
        return false;
    }
    l.clip = env().row_available && env().row_available(kClipRow) && env().symbol("ui/MapCenteringOpen", &centering) &&
             env().constant("map/centering.scope", &l.centering_scope) && small(l.centering_scope, 0x1000);
    g_ml = l;
    // the draw link and the mid first, then the frame: each records only into the collector the frame link begins
    KilnResult rc = env().hook_raw(draw, "ui.map/MapCanvasDraw", 0, reinterpret_cast<void*>(&hk_map_draw),
                                   reinterpret_cast<void**>(&g_map_draw_next));
    if (rc == KILN_OK && l.clip) {
        if (env().hook_mid(centering, "ui.map/MapCenteringOpen", &on_centering) != KILN_OK) {
            logf(KILN_LOG_WARN, "kiln.map: hooking MapCenteringFrame failed: the view has no clip rectangle");
            g_ml.clip = false;
        }
    }
    if (rc == KILN_OK)
        rc = env().hook_raw(frame, "ui.map/GameUiFrame", 90, reinterpret_cast<void*>(&hk_map_frame),
                            reinterpret_cast<void**>(&g_map_frame_next));
    if (rc != KILN_OK || !g_map_draw_next || !g_map_frame_next) {
        logf(KILN_LOG_ERROR, "kiln.map: hooking the map screen failed (%d): no map view (the game's map is untouched)", rc);
        return false;
    }
    logf(KILN_LOG_INFO, "kiln.map: the world map's view is read in each UI frame (clip %s)", g_ml.clip ? "on" : "off");
    return true;
}

struct MapInstaller {
    MapInstaller() { set_installer(kListMap, &install_map); }
} g_map_installer;

KilnResult KILN_CALL map_view(KilnMapView* out) {
    if (!out || out->size < sizeof(KilnMapView)) return KILN_ERR_INVALID_ARGUMENT;
    try {
        if (!env().client_side || !env().client_side()) return KILN_ERR_UNAVAILABLE;
        if (!ensure_installed(kListMap)) return KILN_ERR_UNAVAILABLE;
        KilnMapView v;
        {
            std::lock_guard lk(map_mu());
            v = g_map_latest;
        }
        const uint64_t now = env().tick_ms ? env().tick_ms() : 0;
        v.size = sizeof v;
        v.age_ms = v.capture_ms && now >= v.capture_ms ? now - v.capture_ms : 0;
        std::memcpy(out, &v, sizeof v);  // a larger caller struct keeps its tail
        return KILN_OK;
    } catch (...) {
        return KILN_ERR_INTERNAL;
    }
}

const KilnMapApi g_map_api = {{sizeof(KilnMapApi), KILN_MAP_VERSION}, &map_view};

}  // namespace

const KilnMapApi* map_table() { return &g_map_api; }

void map_reset_for_tests() {
    reset_for_tests();
    g_ml = MapLayout{};
    g_map_frame_next = nullptr;
    g_map_draw_next = nullptr;
    t_map = nullptr;
    std::lock_guard lk(map_mu());
    g_map_latest = KilnMapView{};
}

}  // namespace kiln::uivalues
