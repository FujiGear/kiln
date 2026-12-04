// SPDX-License-Identifier: MIT
// The real new_boot_id() body, with deterministic entropy providers to exercise success and failure, not the clock.
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <string>
#include "nlohmann/json.hpp"

namespace {
bool system_ok = false, device_ok = false;
constexpr int BCRYPT_USE_SYSTEM_PREFERRED_RNG = 2;
int BCryptGenRandom(void*, unsigned char* bytes, size_t n, int) {
    if (!system_ok) return -1;
    for (size_t i = 0; i < n; ++i) bytes[i] = static_cast<unsigned char>(i);
    return 0;
}
struct TestRandom {
    TestRandom() { if (!device_ok) throw std::runtime_error("no entropy"); }
    uint32_t operator()() { return 0x09090909; }
};
// The old fallback uses these fixed clocks and PID. They must not stand in for random bytes.
struct LARGE_INTEGER { int64_t QuadPart = 1234; };
struct FILETIME { uint32_t dwHighDateTime = 5678, dwLowDateTime = 90; };
[[maybe_unused]] void QueryPerformanceCounter(LARGE_INTEGER*) {}
[[maybe_unused]] void GetSystemTimeAsFileTime(FILETIME*) {}
[[maybe_unused]] uint32_t GetCurrentProcessId() { return 42; }
#include "boot_json_block.inc"
#include "boot_id_random.inc"
}

int main() {
    int failed = 0;
    const auto check = [&](bool ok, const char* text) {
        std::printf("%s boot id: %s\n", ok ? "PASS" : "FAIL", text);
        failed += !ok;
    };
    system_ok = true;
    check(new_boot_id() == "000102030405060708090a0b0c0d0e0f", "uses all 128 system RNG bits");
    system_ok = false; device_ok = true;
    check(new_boot_id() == "09090909090909090909090909090909",
          "uses random_device when the system call fails");
    device_ok = false;
    check(new_boot_id().empty(), "no entropy means no id, never a clock/PID identity");
    return failed ? 1 : 0;
}
