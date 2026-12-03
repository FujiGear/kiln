// SPDX-License-Identifier: MIT
#include <cstdlib>
#include <string_view>

#include "../combat_internal.h"
#include "services/kiln_caps.h"

namespace kc {
HitOffsets H;  // the captured hit fields shelter.cpp's drops_hit reads (combat.cpp's resolve() sets them)
void* component(uintptr_t, uint32_t, uint32_t, uint64_t*) { std::abort(); }
bool read_u8(const void*, uint8_t*) { std::abort(); }
bool read_u32(const void*, uint32_t*) { std::abort(); }
bool copy_bytes(void*, const void*, size_t) { std::abort(); }
namespace shelter {
void boot(const KilnApi*, KilnOwner, bool);
void on_ready();
}
}

int main() {
    static KilnCapsApi caps{};
    static bool reported = false;
    caps.report = [](KilnOwner, KilnStr, uint32_t, uint32_t, KilnStr detail) -> KilnResult {
        reported = std::string_view(detail.ptr, detail.len).find("kiln.world is not here") != std::string_view::npos;
        return KILN_OK;
    };
    KilnApi api{};
    api.service = [](KilnStr name, uint32_t) -> const void* {
        return std::string_view(name.ptr, name.len) == KILN_CAPS_SERVICE ? &caps : nullptr;
    };
    api.feature = [](KilnStr) { return false; };
    api.log = [](KilnOwner, int32_t, KilnStr) {};
    api.register_service = [](KilnOwner, KilnStr, const void*) -> KilnResult { return KILN_OK; };
    kc::shelter::boot(&api, 1, true);
    kc::shelter::on_ready();
    return reported ? 0 : 1;
}
