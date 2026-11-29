// SPDX-License-Identifier: MIT
// Host-only copy of game.cpp's portable helpers (Guid, the fixed-point metres) for the tests that link kiln.spawn's
// portable sources without game.cpp (which hooks the engine): catalog_test.cpp, gate_spawn_test.cpp. Include it in one
// translation unit of a test.
#pragma once
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <string_view>

#include "game.h"

namespace kspawn {

bool Guid::zero() const {
    for (uint8_t v : b)
        if (v) return false;
    return true;
}
bool Guid::operator==(const Guid& o) const { return std::memcmp(b, o.b, 16) == 0; }
bool Guid::operator<(const Guid& o) const { return std::memcmp(b, o.b, 16) < 0; }

std::string Guid::text() const {
    char s[40];
    std::snprintf(s, sizeof s, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", b[3], b[2], b[1],
                  b[0], b[5], b[4], b[7], b[6], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    return s;
}

bool Guid::parse(std::string_view s, Guid* out) {
    uint8_t hex[16];
    int n = 0, half = -1;
    for (char c : s) {
        int v;
        if (c >= '0' && c <= '9') v = c - '0';
        else if (c >= 'a' && c <= 'f') v = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') v = c - 'A' + 10;
        else if (c == '-' || c == '{' || c == '}' || c == ' ') continue;
        else return false;
        if (n >= 16) return false;
        if (half < 0) half = v;
        else {
            hex[n++] = static_cast<uint8_t>(half << 4 | v);
            half = -1;
        }
    }
    if (n != 16 || half >= 0) return false;
    const int order[16] = {3, 2, 1, 0, 5, 4, 7, 6, 8, 9, 10, 11, 12, 13, 14, 15};
    for (int i = 0; i < 16; ++i) out->b[i] = hex[order[i]];
    return true;
}

double fixed_to_m(int64_t v) { return static_cast<double>(v) / 4294967296.0; }
int64_t m_to_fixed(double m) { return std::llround(m * 4294967296.0); }

}  // namespace kspawn
