// SPDX-License-Identifier: MIT
// gate: binder stations (reader-local captured layouts; no hooks or game-memory reads)
#pragma once
#include "transaction_layout.h"

namespace kitems::station_layout {
// Since 0.2.0-dev.32.15: independent groups. Never fold these into items.transaction, G.read or G.fill_ok:
// those primitives also serve consumers that do not read any of these fields.
struct Stock {
    int64_t bases = 0, arg4 = 0, position = 0, mode = 0;
    bool ok = false;
};
struct Preview {
    int64_t flags = 0, mode = 0;
    bool ok = false;
};
struct Fill {
    int64_t bases = 0, position = 0, network_fuel = 0;
    bool ok = false;
};
struct Player {
    int64_t infos = 0, permissions = 0, session = 0, stride = 0;
    bool ok = false;
};
struct Stack {
    int64_t item = 0, count = 0, stride = 0;
    bool ok = false;
};

template <class Constant>
bool stock(bool feature, Constant c, int64_t tx_size, Stock* s) {
    return s->ok = feature && c("stations/tx.bases", &s->bases) && c("stations/tx.arg4", &s->arg4) &&
                   c("stations/tx.position", &s->position) && c("stations/tx.mode", &s->mode) &&
                   layout_field_fits(s->bases, sizeof(uint64_t), tx_size) &&
                   layout_field_fits(s->arg4, sizeof(uint64_t), tx_size) &&
                   layout_field_fits(s->position, sizeof(float[3]), tx_size) &&
                   layout_field_fits(s->mode, sizeof(uint8_t), tx_size);
}
template <class Constant>
bool preview(bool feature, Constant c, int64_t tx_size, Preview* p) {
    return p->ok = feature && c("items/tx.flags", &p->flags) && c("stations/tx.mode", &p->mode) &&
                   layout_field_fits(p->flags, sizeof(uint8_t), tx_size) &&
                   layout_field_fits(p->mode, sizeof(uint8_t), tx_size);
}
template <class Constant>
bool fill(bool feature, Constant c, int64_t setup_size, Fill* f) {
    return f->ok = feature && c("stations/setup.bases", &f->bases) && c("stations/setup.position", &f->position) &&
                   c("stations/setup.network_fuel", &f->network_fuel) &&
                   layout_field_fits(f->bases, sizeof(uint64_t), setup_size) &&
                   layout_field_fits(f->position, sizeof(float[3]), setup_size) &&
                   layout_field_fits(f->network_fuel, sizeof(uint64_t), setup_size);
}
template <class Constant>
bool player(bool feature, Constant c, Player* p) {
    return p->ok = feature && c("crafting/bases.players", &p->infos) && c("crafting/player.permissions", &p->permissions) &&
                   c("players/info.handle", &p->session) && c("crafting/player.stride", &p->stride) &&
                   p->infos >= 0 && layout_field_fits(p->permissions, sizeof(uint8_t), p->stride) &&
                   layout_field_fits(p->session, sizeof(uint32_t), p->stride);
}
template <class Constant>
bool stack(bool feature, Constant c, int64_t scratch_stride, Stack* s) {
    // ResolveVec and the single-input scratch buffer still use their existing fixed-width storage. Refuse that
    // reader if the game's stride changes; never let ResolveRecipeInputs write past the caller's inline buffer.
    return s->ok = feature && c("stations/stack.item", &s->item) && c("stations/stack.count", &s->count) &&
                   c("stations/stack.size", &s->stride) && s->stride == scratch_stride &&
                   layout_field_fits(s->item, sizeof(uint32_t), s->stride) &&
                   layout_field_fits(s->count, sizeof(uint32_t), s->stride);
}
}  // namespace kitems::station_layout
