// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
#include <chrono>
inline uint64_t g_test_tick_ms = 1000;  // a test moves the clock (prefer_test.cpp: expiry)
inline uint64_t GetTickCount64() { return g_test_tick_ms; }
struct LARGE_INTEGER { int64_t QuadPart = 0; };
inline void QueryPerformanceCounter(LARGE_INTEGER* out) {
    out->QuadPart = std::chrono::steady_clock::now().time_since_epoch().count();
}
inline void QueryPerformanceFrequency(LARGE_INTEGER* out) { out->QuadPart = 1000000000; }
