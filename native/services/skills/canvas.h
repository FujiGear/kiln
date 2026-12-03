// SPDX-License-Identifier: MIT
// kiln.skills.canvas (since 0.2.0-dev.32.13): the game's skill-tree page as this client draws it, and the game's own
// glide of its view (canvas.cpp; ABI native/core/abi/services/kiln_skills_canvas.h).
#pragma once
#include "kiln_api.h"

namespace kiln::skills::canvas {

// kiln_plugin_main: resolves skills.canvas (a game client whose build qualifies it), links the page's draw function and
// publishes kiln.skills.canvas (also where it is off: its state says why).
KilnResult init(const KilnApi* api, KilnOwner owner);
// on_ready: the world events that end a copy and a waiting glide.
void ready();

}  // namespace kiln::skills::canvas
