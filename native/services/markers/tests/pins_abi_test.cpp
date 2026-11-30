// SPDX-License-Identifier: MIT
// Contract only: compile and inspect layout, never load a game or service.
#include <cstddef>
#include <cstdio>
#include <type_traits>
#include "services/kiln_pins.h"

#define SIZE(t, n) static_assert(sizeof(t) == (n), #t)
#define AT(t, f, n) static_assert(offsetof(t, f) == (n), #t "." #f)
static_assert(sizeof(void*) == 8, "64-bit host");
static_assert(KILN_PINS_VERSION == 1);
static_assert(KILN_PIN_ADDED == 1 && KILN_PIN_CHANGED == 2 && KILN_PIN_REMOVED == 3 && KILN_PIN_RESET == 4);
static_assert(KILN_PIN_WHITE == 0 && KILN_PIN_RED == 1 && KILN_PIN_GREEN == 2 && KILN_PIN_BLUE == 3 &&
              KILN_PIN_YELLOW == 4 && KILN_PIN_PURPLE == 5 && KILN_PIN_TURQUOISE == 6 && KILN_PIN_BLACK == 7);
SIZE(KilnPin, 176);
AT(KilnPin, size, 0);
AT(KilnPin, reserved, 4);
AT(KilnPin, id, 8);
AT(KilnPin, x, 16);
AT(KilnPin, y, 24);
AT(KilnPin, z, 32);
AT(KilnPin, type, 40);
AT(KilnPin, colour, 44);
AT(KilnPin, name_len, 45);
AT(KilnPin, reserved2, 46);
AT(KilnPin, name, 48);
SIZE(KilnPinEvent, 368);
AT(KilnPinEvent, kind, 4);
AT(KilnPinEvent, sequence, 8);
AT(KilnPinEvent, before, 16);
AT(KilnPinEvent, after, 192);
SIZE(KilnPinsStatus, 288);
AT(KilnPinsStatus, capabilities, 4);
AT(KilnPinsStatus, epoch, 8);
AT(KilnPinsStatus, generation, 12);
AT(KilnPinsStatus, count, 16);
AT(KilnPinsStatus, sequence, 24);
AT(KilnPinsStatus, detail, 32);
SIZE(KilnPinResult, 456);
AT(KilnPinResult, status, 4);
AT(KilnPinResult, ticket, 8);
AT(KilnPinResult, native_result, 16);
AT(KilnPinResult, pin, 24);
AT(KilnPinResult, reason, 200);
SIZE(KilnPinsApi, 56);
AT(KilnPinsApi, status, 8);
AT(KilnPinsApi, snapshot, 16);
AT(KilnPinsApi, subscribe, 24);
AT(KilnPinsApi, unsubscribe, 32);
AT(KilnPinsApi, create, 40);
AT(KilnPinsApi, remove, 48);
static_assert(std::is_same_v<decltype(KilnPinsApi::status), KilnResult(KILN_CALL*)(KilnPinsStatus*)>);
static_assert(std::is_same_v<decltype(KilnPinsApi::snapshot), KilnResult(KILN_CALL*)(KilnPin*, uint32_t, uint32_t*)>);
static_assert(std::is_same_v<decltype(KilnPinsApi::subscribe),
                            KilnResult(KILN_CALL*)(KilnOwner, KilnPinEventFn, void*, KilnHandle*)>);
static_assert(std::is_same_v<decltype(KilnPinsApi::unsubscribe), KilnResult(KILN_CALL*)(KilnHandle)>);
static_assert(std::is_same_v<decltype(KilnPinsApi::create),
                            KilnResult(KILN_CALL*)(KilnOwner, const KilnPin*, KilnPinDoneFn, void*, uint64_t*)>);
static_assert(std::is_same_v<decltype(KilnPinsApi::remove),
                            KilnResult(KILN_CALL*)(KilnOwner, uint64_t, KilnPinDoneFn, void*, uint64_t*)>);
static_assert(std::is_same_v<KilnPinEventFn, void(KILN_CALL*)(const KilnPinEvent*, void*)>);
static_assert(std::is_same_v<KilnPinDoneFn, void(KILN_CALL*)(const KilnPinResult*, void*)>);

int main() {
    std::puts("PASS kiln_pins.h: 5 v1 sizes, 32 field offsets, 8 function signatures (64-bit host)");
}
