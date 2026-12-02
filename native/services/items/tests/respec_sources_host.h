// SPDX-License-Identifier: MIT
// Compile the respec payment fixture on a Linux runner. C++ exceptions model guards, not Windows SEH. These loader and
// building-hook paths are not exercised; fail if a fixture unexpectedly reaches one. Only ReceivedTag from received.cpp
// is exercised: its commit hook (including __finally) is never called and is not a host-test claim.
#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>

using HMODULE = void*;
using SIZE_T = size_t;
using ULONG_PTR = uintptr_t;
inline void GetCurrentThreadStackLimits(ULONG_PTR*, ULONG_PTR*) { std::abort(); }
inline unsigned long GetEnvironmentVariableA(const char*, char*, unsigned long) { std::abort(); }
inline thread_local unsigned long respec_host_exception = 0;
inline unsigned long GetExceptionCode() { return respec_host_exception; }
inline void RaiseException(unsigned long code, unsigned long, unsigned long, const uintptr_t*) {
    respec_host_exception = code;
    throw code;
}
inline uint64_t GetTickCount64() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
inline HMODULE GetModuleHandleW(const wchar_t*) { return nullptr; }
inline void* GetProcAddress(HMODULE, const char*) { std::abort(); }
inline void* VirtualAlloc(void*, SIZE_T, uint32_t, uint32_t) { std::abort(); }
inline void* _AddressOfReturnAddress() { std::abort(); }
constexpr uint32_t MEM_COMMIT = 0x1000, MEM_RESERVE = 0x2000, PAGE_READWRITE = 4;
#define EXCEPTION_EXECUTE_HANDLER 1
#define __fastcall
#define __declspec(x)
#define __try try
#define __except(...) catch (...)
#define __finally catch (...)

namespace kiln {
template <class ReadOriginal>
uintptr_t game_call_of(uintptr_t, uintptr_t, ReadOriginal&&) noexcept { std::abort(); }
inline void module_name(uintptr_t, char*, size_t) noexcept { std::abort(); }
}
