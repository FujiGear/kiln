// SPDX-License-Identifier: MIT
// gate: binder itemState inventoryState (the inventory transaction's captured read/write layout)
#pragma once
#include <cstdint>

namespace kitems {

// Since 0.2.0-dev.32.14: no historical-offset fallback. Keep every field within the transaction or its op record;
// subtraction, not offset + width, also rejects overflowing captures. The caller holds items.transaction on false.
template <class Constant, class Layout>
bool resolve_transaction_layout(Constant constant, int64_t tx_size, Layout* e) {
    const auto fits = [](int64_t offset, int64_t width, int64_t size) {
        return offset >= 0 && size >= width && offset <= size - width;
    };
    return constant("items/tx.attributes", &e->tx_attributes) && constant("items/tx.owner", &e->tx_owner) &&
           constant("items/tx.slot_selection", &e->tx_slot_selection) && constant("items/tx.empty_state", &e->tx_empty_state) &&
           constant("items/op.type", &e->op_type) && constant("items/op.item", &e->op_item) &&
           constant("items/op.amount", &e->op_amount) && constant("items/op.pide", &e->op_pide) &&
           constant("items/op.emptied", &e->op_emptied) && constant("items/op.stride", &e->op_stride) &&
           fits(e->tx_attributes, sizeof(void*), tx_size) && fits(e->tx_owner, sizeof(uint64_t), tx_size) &&
           fits(e->tx_slot_selection, sizeof(uint64_t), tx_size) && fits(e->tx_empty_state, sizeof(uint64_t), tx_size) &&
           fits(0, sizeof(uint64_t), e->op_stride) && fits(e->op_type, sizeof(uint8_t), e->op_stride) &&
           fits(e->op_item, sizeof(uint32_t), e->op_stride) && fits(e->op_amount, sizeof(uint16_t), e->op_stride) &&
           fits(e->op_pide, sizeof(uint32_t), e->op_stride) && fits(e->op_emptied, sizeof(uint8_t), e->op_stride);
}

}  // namespace kitems
