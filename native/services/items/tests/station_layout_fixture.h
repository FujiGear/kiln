// SPDX-License-Identifier: MIT
#pragma once
// The existing fake game's formats. These values are fixture data, never production fallbacks.
template <class Game>
void seed_station_layout(Game& game) {
    game.stock_layout = {0x68, 0x70, 0x80, 0xb1, true};
    game.preview_layout = {0xb0, 0xb1, true};
    game.fill_layout = {0xd8, 0xe0, 0x68, true};
    game.player_layout = {0x10, 0x9d, 4, 0xa0, true};
    game.stack_layout = {0x10, 0x14, 24, true};
}
