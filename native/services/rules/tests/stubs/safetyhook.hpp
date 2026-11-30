// SPDX-License-Identifier: MIT
#pragma once
#include <cstdint>
namespace safetyhook {
struct Xmm {
    float f32[4]{};
};
struct Context {
    uintptr_t rbp = 0, rdi = 0, rsp = 0, rsi = 0, rax = 0, rbx = 0, rcx = 0, rdx = 0;
    uintptr_t r8 = 0, r9 = 0, r10 = 0, r11 = 0, r12 = 0, r13 = 0, r14 = 0, r15 = 0, rflags = 0;
    Xmm xmm0, xmm1, xmm2, xmm3, xmm4, xmm5, xmm6, xmm7, xmm8, xmm9, xmm10, xmm11, xmm12, xmm13, xmm14, xmm15;
};
struct InlineHook {
    void* target = nullptr;
    explicit operator bool() const { return target != nullptr; }
    template <typename R, typename... A> R call(A... args) {
        return reinterpret_cast<R(*)(A...)>(target)(args...);
    }
};
struct MidHook {
    bool present = false;
    explicit operator bool() const { return present; }
};
inline bool test_fail_inline = false;
inline InlineHook create_inline(void* target, void*) { return {test_fail_inline ? nullptr : target}; }
inline MidHook create_mid(void* target, void(*)(Context&)) { return {target != nullptr}; }
}
using SafetyHookInline = safetyhook::InlineHook;
using SafetyHookMid = safetyhook::MidHook;
