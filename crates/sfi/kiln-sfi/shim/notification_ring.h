/* SPDX-License-Identifier: MIT */
#ifndef SFI_NOTIFICATION_RING_H
#define SFI_NOTIFICATION_RING_H
#include "monitor.h"
/* What <stdatomic.h>'s ATOMIC_*_LOCK_FREE say for an always lock-free type: 2. MSVC's cl says 1 ("sometimes") for every
 * type (vcruntime_c11_stdatomic.h), though its x64 C11 atomics of 1 to 8 bytes are always interlocked instructions. */
#if defined(_MSC_VER) && !defined(__clang__) && defined(_M_X64)
#define SFI_ALWAYS_LOCK_FREE 1
#else
#define SFI_ALWAYS_LOCK_FREE 2
#endif
void sfi_ring_publish(uint32_t kind,const uint16_t* name,uint32_t length,uint64_t owner);
void sfi_ring_poll(uint64_t after,SfiBreach* event,uint32_t* state);
uint64_t sfi_ring_sequence(void);
#endif
