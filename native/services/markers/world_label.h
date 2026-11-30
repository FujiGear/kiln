// SPDX-License-Identifier: MIT
// The world surface's draw decision, shared with the Linux host test. Compass drawing stays separate.
#ifndef KILN_MARKERS_WORLD_LABEL_H
#define KILN_MARKERS_WORLD_LABEL_H
#include <cstddef>
#include <string>
#include "services/kiln_render.h"

namespace kmk {
inline bool has_text_styles(const KilnRenderApi* render) {
    return render && render->header.size >= offsetof(KilnRenderApi, text_styled) + sizeof(render->text_styled) && render->text_styled;
}

inline void draw_world_label(const KilnRenderApi& render, float x, float y, float scale, uint32_t rgba,
                             const std::string& text, uint32_t text_style, bool show_icon) {
    if (show_icon) {
        const float r = 5 * scale;
        const float xy[8] = {x, y - r, x + r, y, x, y + r, x - r, y};
        render.polyline(xy, 4, rgba, 1.0f, 1, 1);
        render.polyline(xy, 4, 0x000000c0u, 1.0f, 1, 0);
    }
    if (text.empty()) return;
    if (text_style && has_text_styles(&render))
        render.text_styled(text_style, x, y - 24 * scale, text.c_str(), 0, KILN_RENDER_TEXT_CENTER_X);
    else
        render.text(x, y - 24 * scale, rgba, 14 * scale, KILN_RENDER_TEXT_CENTER_X | KILN_RENDER_TEXT_OUTLINE,
                    KilnStr{text.data(), text.size()});
}
} // namespace kmk
#endif
