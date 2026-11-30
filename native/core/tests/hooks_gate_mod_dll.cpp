// SPDX-License-Identifier: MIT
// gate-native-mod.dll / kiln-gate-own.dll for hooks_gate_test.exe: "an old native mod" (and, under a kiln-*.dll name,
// "one of Kiln's own modules") calling kiln.hooks' old memory members, so their return addresses are in this module.
// gate-unload-mod.dll: the same, loaded and freed by the test (module-unload). Not deployed.
#include <cstddef>
#include <cstdint>

#include "kiln_api.h"
#include "services/kiln_hooks.h"

namespace {
volatile int g_calls = 0;  // a side effect after each call: no tail call, the return address stays in this module
}

extern "C" __declspec(dllexport) KilnResult mod_write(const KilnHooksApi* h, uintptr_t a, const void* src, size_t n) {
    const KilnResult rc = h->write(a, src, n);
    g_calls = g_calls + 1;
    return rc;
}
extern "C" __declspec(dllexport) KilnResult mod_read(const KilnHooksApi* h, uintptr_t a, void* dst, size_t n) {
    const KilnResult rc = h->read(a, dst, n);
    g_calls = g_calls + 1;
    return rc;
}
extern "C" __declspec(dllexport) KilnResult mod_patch(const KilnHooksApi* h, KilnOwner owner, uintptr_t a, const void* b,
                                                      size_t n, KilnHandle* out) {
    const KilnResult rc = h->patch(owner, a, b, n, out);
    g_calls = g_calls + 1;
    return rc;
}
// an address inside this module's code (a caller of KilnApi's advanced members)
extern "C" __declspec(dllexport) const void* mod_code() { return reinterpret_cast<const void*>(&mod_write); }
