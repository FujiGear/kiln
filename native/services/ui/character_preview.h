// SPDX-License-Identifier: MIT
#pragma once
#include "services/kiln_preview.h"
#include "character_preview_inputs.h"

namespace kui {
const KilnPreviewApi* preview_table();
void preview_ready(const KilnApi* api, KilnOwner owner);
// Main/client thread only (the recording hook in step 2c). Fresh singleton lookup every call, a completely owned
// copy under SEH; false leaves an empty snapshot. No rendering, engine preview calls or UI play-data writes here.
bool preview_snapshot(kpreview::Inputs* out);
// Image-source records only. No pixels, texture, descriptor or GPU allocation in step 1.
KilnHandle image_create_preview(KilnOwner owner, uint32_t width, uint32_t height);
void image_preview_resize(KilnHandle image, uint32_t width, uint32_t height);
void image_free(KilnHandle image);
}
