// SPDX-License-Identifier: MIT
#pragma once
// The tools impact binding's entry: gameplay/TerraformImpact, Result* fn(Result* out, ArgSlice* args, NativeCtx* ctx).
// The binding detours that entry and calls on with copied arguments, so all it relies on is the native ABI: out in rcx
// (and returned), args in rdx, ctx in r8. It reads no callee-saved register and nothing of the function's frame; the
// tool hooks under it (carve, building removal, history, cost) are entry detours of its callees on the same thread.
// Qualified per build by the entry's shape, re-derived from each build's code (docs/re/terrain-tool-carve.md,
// impact_entry_sigdb_test.py): it homes r8 and rcx, pushes rbp, rbx and rsi, then three callee-saved registers of
// r12..r15 in order. Which three is the compiler's register choice (server 26430253 and client 26430625: r13 r14 r15;
// server 27054986: r12 r13 r15), so it is not part of the shape. The next instruction must be lea rbp,[rsp+disp32],
// not a fourth push: client 26430625's unrelated function at 0xac4680 shares the first 19 bytes of an allowed choice.
#include <cstddef>
#include <cstdint>

namespace kt {
// mov [rsp+0x18],r8; mov [rsp+8],rcx; push rbp; push rbx; push rsi
inline constexpr uint8_t impact_entry_prefix[]={0x4c,0x89,0x44,0x24,0x18,0x48,0x89,0x4c,0x24,0x08,0x55,0x53,0x56};
// then this many pushes of r12..r15 (41 54 .. 41 57), each register above the one before
inline constexpr size_t impact_entry_saves=3;
// lea rbp,[rsp+disp32]: pin the frame instruction, not its build-dependent displacement.
inline constexpr uint8_t impact_entry_suffix[]={0x48,0x8d,0xac,0x24};
inline constexpr size_t impact_entry_push_end=sizeof(impact_entry_prefix)+2*impact_entry_saves;
inline constexpr size_t impact_entry_size=impact_entry_push_end+sizeof(impact_entry_suffix);

inline bool impact_entry_shape(const uint8_t (&entry)[impact_entry_size]) noexcept {
    for (size_t i=0;i<sizeof(impact_entry_prefix);++i)
        if (entry[i]!=impact_entry_prefix[i]) return false;
    uint8_t last=0x53; // push r12 is 41 54
    for (size_t i=sizeof(impact_entry_prefix);i<impact_entry_push_end;i+=2) {
        if (entry[i]!=0x41 || entry[i+1]<=last || entry[i+1]>0x57) return false;
        last=entry[i+1];
    }
    for (size_t i=0;i<sizeof(impact_entry_suffix);++i)
        if (entry[impact_entry_push_end+i]!=impact_entry_suffix[i]) return false;
    return true;
}
} // namespace kt
