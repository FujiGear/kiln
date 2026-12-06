// SPDX-License-Identifier: MIT
#include <cstring>
#include "check.h"
#include "world_label.h"
#include "services/kiln_markers.h"

namespace {
int plain, styled, polys, rects, images;
float filled_width;
float x_seen, y_seen, size_seen;
uint32_t style_seen, flags_seen, rgba_seen;
std::string text_seen;
void KILN_CALL text(float x, float y, uint32_t rgba, float size, uint32_t flags, KilnStr text) {
    ++plain; x_seen = x; y_seen = y; rgba_seen = rgba; size_seen = size; flags_seen = flags;
    text_seen.assign(text.ptr, text.len);
}
KilnResult KILN_CALL text_styled(uint32_t style, float x, float y, const char* text, float size, uint32_t flags) {
    ++styled; style_seen = style; x_seen = x; y_seen = y; size_seen = size; flags_seen = flags; text_seen = text;
    return KILN_OK;
}
void KILN_CALL polyline(const float* xy, uint32_t count, uint32_t, float thickness, int32_t closed, int32_t filled) {
    ++polys;
    CHECK(count == 4 && thickness == 1 && closed == 1);
    CHECK(xy[0] == 100 && xy[1] == 190 && xy[2] == 110 && xy[3] == 200);
    CHECK(filled == (polys % 2));
}
void KILN_CALL rect(float x0, float, float x1, float, uint32_t, float, float, int32_t filled) {
    ++rects; if (rects == 2 && filled) filled_width = x1 - x0;
}
void KILN_CALL image(KilnHandle handle, float, float, float, float, float, float, float, float, uint32_t) {
    ++images; CHECK(handle == 42);
}
void reset() { plain = styled = polys = rects = images = 0; }
}

int main() {
    KilnRenderApi api{};
    api.header = {sizeof api, KILN_RENDER_VERSION};
    api.text = &text; api.text_styled = &text_styled; api.polyline = &polyline;
    kmk_test::begin();
    kmk::draw_world_label(api, 100, 200, 2, 0x123456ff, "Player", 1, true);
    CHECK(styled == 1 && plain == 0 && polys == 2);
    CHECK(style_seen == 1 && x_seen == 100 && y_seen == 152 && size_seen == 0);
    CHECK(flags_seen == KILN_RENDER_TEXT_CENTER_X && text_seen == "Player");
    kmk_test::end("world_label.style_and_v4");
    kmk_test::begin(); reset();
    api.header.size = offsetof(KilnRenderApi, text_styled); // v3, no tail; pointer below must not be read
    kmk::draw_world_label(api, 100, 200, 2, 0x123456ff, "Player", 1, true);
    CHECK(plain == 1 && styled == 0 && polys == 2);
    CHECK(x_seen == 100 && y_seen == 152 && size_seen == 28 && rgba_seen == 0x123456ff);
    CHECK(flags_seen == (KILN_RENDER_TEXT_CENTER_X | KILN_RENDER_TEXT_OUTLINE));
    kmk_test::end("world_label.v3_falls_back");
    kmk_test::begin(); reset(); api.header.size = sizeof api;
    kmk::draw_world_label(api, 100, 200, 2, 0x123456ff, "Player", 1, false);
    CHECK(styled == 1 && plain == 0 && polys == 0);
    kmk_test::end("world_label.no_icon");
    kmk_test::begin(); reset();
    kmk::draw_world_label(api, 100, 200, 2, 0x123456ff, "Player", 0, true);
    CHECK(plain == 1 && styled == 0 && polys == 2);
    CHECK(size_seen == 28 && rgba_seen == 0x123456ff && text_seen == "Player");
    kmk_test::end("world_label.none_unchanged");
    kmk_test::begin(); reset(); api.text_styled = nullptr;
    kmk::draw_world_label(api, 100, 200, 2, 0x123456ff, "Player", 1, false);
    CHECK(plain == 1 && styled == 0 && polys == 0);
    reset(); kmk::draw_world_label(api, 100, 200, 2, 0x123456ff, "", 1, false);
    CHECK(plain == 0 && styled == 0 && polys == 0);
    kmk_test::end("world_label.null_tail_and_empty_text");
    kmk_test::begin(); reset(); api.rect = &rect; api.image = &image;
    kmk::draw_world_label(api, 100, 200, 2, 0x123456ff, "Player", 0, true,
                         KILN_MARKER_APPEAR_DISTANCE | KILN_MARKER_APPEAR_BAR, .75f, 42, 0, 125);
    CHECK(images == 1 && polys == 0);
    CHECK(plain == 2 && text_seen == "125m");
    CHECK(rects == 3 && filled_width == 84); // 56px * scale 2 * .75
    kmk_test::end("world_label.picture_distance_and_graphical_bar");
    return kmk_test::finish("world_label_test");
}
