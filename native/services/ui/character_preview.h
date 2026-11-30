// SPDX-License-Identifier: MIT
#pragma once
#include "services/kiln_preview.h"

namespace kui {
const KilnPreviewApi* preview_table();
void preview_ready(const KilnApi* api, KilnOwner owner);
// Image-source records only. No pixels, texture, descriptor or GPU allocation in step 1.
KilnHandle image_create_preview(KilnOwner owner, uint32_t width, uint32_t height);
void image_preview_resize(KilnHandle image, uint32_t width, uint32_t height);
void image_free(KilnHandle image);
}
