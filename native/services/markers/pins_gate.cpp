// SPDX-License-Identifier: MIT
// The Gate's personalPins kind (pins_gate.h). No game memory here: kiln.pins' table does every read and queues every write.
#include "pins_gate.h"

#include <cstdio>
#include <cstring>
#include <string>

namespace kmk::pins {
namespace {
namespace cg = kiln::clientgate;
namespace gs = kiln::gate::schema;

const KilnPinsApi* api_of(void* user) { return static_cast<const KilnPinsApi*>(user); }

// count: the published copy's size (kiln.pins' count query, under its lock); no copy yet (a menu, no character, a
// dedicated server, a build Kiln has not checked): unavailable, not a stale or made-up 0
KilnResult read(void* user, uint32_t field, const KilnGateKey&, KilnContentValue* out) {
    if (field != 0) return KILN_ERR_INVALID_ARGUMENT;
    const KilnPinsApi* api = api_of(user);
    uint32_t count = 0;
    if (!api || !api->snapshot || api->snapshot(nullptr, 0, &count) != KILN_OK) return KILN_ERR_UNAVAILABLE;
    *out = cg::vint(count);
    return KILN_OK;
}

// A Gate call's receipt is its admission (queued, with the ticket); its outcome is the pin's Removed event. kiln.pins
// requires a completion callback and never calls one of a revoked owner.
void KILN_CALL done(const KilnPinResult*, void*) {}

std::string hex(uint64_t id) {
    char text[24];
    std::snprintf(text, sizeof text, "0x%llx", static_cast<unsigned long long>(id));
    return text;
}

// why kiln.pins cannot take it: its status detail ("personal pins are client only", ...)
std::string detail(const KilnPinsApi* api) {
    KilnPinsStatus st{};
    st.size = sizeof st;
    if (api && api->status) api->status(&st);
    std::string why(st.detail, strnlen(st.detail, sizeof st.detail));
    while (!why.empty() && (why.back() == ' ' || why.back() == ';')) why.pop_back();
    return why.empty() ? "kiln.pins cannot remove pins here" : why;
}

void remove(void* user, kiln::gate::actions::Call& c) {
    const KilnPinsApi* api = api_of(user);
    uint64_t id = 0;
    if (!parse_id(c.args.text("id"), &id))
        return c.refuse("gate:range: remove: \"id\" is a pin id (Pin.Id): a nonzero 64-bit number, decimal or 0x hexadecimal");
    uint64_t ticket = 0;
    const KilnResult rc = api && api->remove ? api->remove(c.w.owner, id, &done, nullptr, &ticket) : KILN_ERR_UNAVAILABLE;
    switch (rc) {
    case KILN_OK: return c.applied("{\"queued\":true,\"ticket\":" + std::to_string(ticket) + "}");
    case KILN_ERR_NOT_FOUND:
        return c.refuse("gate:refused: NotFound: no live pin " + hex(id) + ": the id is stale (ids end with their character or session) or the pin is gone");
    case KILN_ERR_UNAVAILABLE: return c.refuse("gate:unavailable: " + detail(api));
    case KILN_ERR_BUFFER_TOO_SMALL: return c.refuse("gate:queue_full: 1024 pin requests wait for the next client steps; retry after a later step");
    case KILN_ERR_REVOKED: return c.refuse("gate:revoked: the calling mod is unloading");
    default: return c.refuse("gate:refused: kiln.pins answered " + std::to_string(rc));
    }
}

cg::Callbacks callbacks(const KilnPinsApi* api) {
    cg::Callbacks cb;
    cb.user = const_cast<KilnPinsApi*>(api);
    cb.read = &read;
    return cb;
}
}  // namespace

bool parse_id(std::string_view text, uint64_t* out) {
    *out = 0;
    unsigned base = 10;
    size_t i = 0;
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) base = 16, i = 2;
    if (i >= text.size()) return false;
    uint64_t v = 0;
    for (; i < text.size(); ++i) {
        const char ch = text[i];
        unsigned d = 0;
        if (ch >= '0' && ch <= '9') d = static_cast<unsigned>(ch - '0');
        else if (base == 16 && ch >= 'a' && ch <= 'f') d = static_cast<unsigned>(ch - 'a') + 10;
        else if (base == 16 && ch >= 'A' && ch <= 'F') d = static_cast<unsigned>(ch - 'A') + 10;
        else return false;
        if (v > (UINT64_MAX - d) / base) return false;  // more than 64 bits
        v = v * base + d;
    }
    if (!v) return false;
    *out = v;
    return true;
}

GateKind::GateKind(const KilnPinsApi* api)
    : kind(gs::kPersonalPinsRegistry, gs::kPersonalPinsFields, gs::kPersonalPinsFieldCount, gs::kPersonalPinsActions,
           gs::kPersonalPinsActionCount, gs::kPersonalPinsKey, KILN_WORLD_CLIENT, gs::kPersonalPinsSide, callbacks(api),
           KILN_GATE_KIND_NO_SAVE | KILN_GATE_KIND_READ_ANY_THREAD) {
    kind.table().on(gs::kPersonalPinsActRemove, &remove, const_cast<KilnPinsApi*>(api));
}

}  // namespace kmk::pins
