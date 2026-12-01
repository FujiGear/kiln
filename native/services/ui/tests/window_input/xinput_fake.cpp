// SPDX-License-Identifier: MIT
// xinput1_4.dll for ui-window-input-test.exe (tests/window_input/harness.cpp; WINEDLLOVERRIDES xinput1_4=n in
// tests/test-window-input-wine.sh): controller 0 reads the buttons the test set, as Windows' and Wine's xinput1_4 do:
//  - XInputGetStateEx at ordinal 100 (no name, as on Windows): the state with the Guide button. Enshrouded asks for
//    ordinal 100 first and only takes XInputGetState by name where it is missing (enshrouded.exe 0x140fd481d).
//  - XInputGetState: goes through the exported XInputGetStateEx (through its entry, as an implementation that routes
//    one export through the other would) and drops the Guide button. Kiln hooks both: one poll must count once.
// Never packaged.
#include <windows.h>

namespace {
struct FakeState {
    DWORD packet;
    WORD buttons;
    BYTE lt, rt;
    SHORT lx, ly, rx, ry;
};
volatile WORD g_buttons = 0;
volatile DWORD g_packet = 0;
volatile LONG g_polls = 0;
}  // namespace

extern "C" {

DWORD WINAPI XInputGetStateEx(DWORD user, FakeState* st) {
    if (user != 0) return ERROR_DEVICE_NOT_CONNECTED;
    if (!st) return ERROR_BAD_ARGUMENTS;
    InterlockedIncrement(&g_polls);
    ZeroMemory(st, sizeof *st);
    st->packet = g_packet;
    st->buttons = g_buttons;
    return ERROR_SUCCESS;
}

using GetStateFn = DWORD(WINAPI*)(DWORD, FakeState*);
GetStateFn volatile g_ex = &XInputGetStateEx;  // through the export's entry (a hook there sees this call too)

DWORD WINAPI XInputGetState(DWORD user, FakeState* st) {
    const DWORD r = g_ex(user, st);
    if (r == ERROR_SUCCESS && st) st->buttons = static_cast<WORD>(st->buttons & ~0x0400u);  // no Guide
    return r;
}

// The test's: controller 0's buttons from now on (a new packet).
void WINAPI KilnFakeXInputSet(WORD buttons) {
    g_buttons = buttons;
    InterlockedIncrement(reinterpret_cast<volatile LONG*>(&g_packet));
}

// The test's: polls the fake answered (through either export).
LONG WINAPI KilnFakeXInputPolls() { return g_polls; }

}  // extern "C"
