// SPDX-License-Identifier: MIT
// gate: binder creatureState (the sampler's guarded engine calls)
// kiln.combat.speed's melee sampler: every read, write and native call it makes, under SEH (sampler_bind.h's SEnv).
// No frame here holds a C++ object with a destructor, as __try requires.
#include <windows.h>

#include <cstdint>
#include <cstring>

namespace kc::sampler::seh {

bool read(uintptr_t at, void* out, size_t n) {
    if (at < 0x10000) return false;
    __try {
        std::memcpy(out, reinterpret_cast<const void*>(at), n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool write(uintptr_t at, const void* in, size_t n) {
    if (at < 0x10000) return false;
    __try {
        std::memcpy(reinterpret_cast<void*>(at), in, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// world/CurrentEntityId: uint32* (accessor, uint32* out)
bool entity(uintptr_t fn, uintptr_t accessor, uint32_t* out) {
    using Fn = uint32_t*(__fastcall*)(void*, uint32_t*);
    __try {
        uint32_t v = 0;
        const uint32_t* p = reinterpret_cast<Fn>(fn)(reinterpret_cast<void*>(accessor), &v);
        *out = p ? *p : 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// speed/SlotToWorld: uint8 (WorldTransform* out, const float3x4* slot, const WorldPosition* origin)
bool slot_to_world(uintptr_t fn, void* out, const void* slot, const void* origin, bool* ok) {
    using Fn = uint8_t(__fastcall*)(void*, const void*, const void*);
    __try {
        *ok = reinterpret_cast<Fn>(fn)(out, slot, origin) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// speed/CastShape: void (ColliderSystem*, uint32 impact, uint32 source, uint32 shape type, ShapeRef*, PosePair*)
bool cast(uintptr_t fn, uintptr_t system, uint32_t impact, uint32_t source, uint32_t type, const void* shape, const void* poses,
          unsigned long* code) {
    using Fn = void(__fastcall*)(void*, uint32_t, uint32_t, uint32_t, const void*, const void*);
    __try {
        reinterpret_cast<Fn>(fn)(reinterpret_cast<void*>(system), impact, source, type, shape, poses);
        return true;
    } __except (*code = GetExceptionCode(), EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// speed/CollisionBackend: bool (void), true on the Jolt path
bool backend(uintptr_t fn, bool* jolt) {
    using Fn = uint8_t(__fastcall*)();
    __try {
        *jolt = reinterpret_cast<Fn>(fn)() != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

}  // namespace kc::sampler::seh
