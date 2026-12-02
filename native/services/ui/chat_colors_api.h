// SPDX-License-Identifier: MIT
// kiln.ui's chat colours (GitHub #44 phase 5; chat_colors.h, chat_colors.cpp): what the rich lines' code (chat_rich.cpp)
// calls, and the little of chat_rich.cpp the colours need.
#pragma once
#include <cstdint>
#include <memory>

#include "chat_colors.h"
#include "kiln_api.h"
#include "services/kiln_types.h"
#include "services/kiln_ui.h"

namespace kui {

// game_install, after the rich lines' hooks went in (chat_rich_install): the markup hooks (feature chat.ui.colors) and
// the name hook (chat.ui.namecolor), unless the player switched them off (kiln.json "ui": {"chatColors": false},
// KILN_CHAT_COLORS=0) or the last start ended while they were acting (kiln/state/chat-colors.trying).
void chat_colors_install();
// The style colours' worker (chat_rich.cpp read_colours), before it reads the colours: adds the extra styles the build's
// markup can resolve to `v` when the markup hooks are in. `tp`: kiln.types; `b`: the keen::FbUiBundle resource.
void chat_colors_extend(chat_rich::Vocabulary& v, const chat_colors::Bundle& b, const KilnTypesApi* tp);
// After each UI frame (the crash guard) and at an orderly exit.
void chat_colors_after_frame();
void chat_colors_exit();
// kiln.ui's chat_lines slot, op KILN_UI_CHAT_LINES_NAMES: the name colour table (Kiln.Ui; any thread).
KilnResult chat_colors_io(KilnUiChatLines* io);
// The Caps flag it adds (KILN_UI_CHAT_FEATURE_NAMECOLOR) and a count that moves when it changes.
uint32_t chat_colors_features();
uint32_t chat_colors_changes();
// The extra styles' parser hooks are still live; rich markup must not emit their tags after a fault.
bool chat_colors_markup_live();

// chat_rich.cpp: the final vocabulary (null until the style colours were read), a request to read it now (a name table
// came before any RichLine), and whether rich lines are on (names are coloured only with them).
std::shared_ptr<const chat_rich::Vocabulary> chat_rich_vocabulary();
void chat_rich_want_vocabulary();
bool chat_rich_live();

}  // namespace kui
