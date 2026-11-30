// SPDX-License-Identifier: MIT
// Writes an RGBA8 picture as a PNG (zlib's deflate; the harness links -lz). Rows top down, straight alpha.
#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include <zlib.h>

namespace harness {

inline bool write_png(const std::string& path, int w, int h, const uint8_t* rgba) {
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (w * 4 + 1));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);  // filter: none
        raw.insert(raw.end(), rgba + static_cast<size_t>(y) * w * 4, rgba + static_cast<size_t>(y + 1) * w * 4);
    }
    uLongf zlen = compressBound(static_cast<uLong>(raw.size()));
    std::vector<uint8_t> z(zlen);
    if (compress2(z.data(), &zlen, raw.data(), static_cast<uLong>(raw.size()), 6) != Z_OK) return false;
    z.resize(zlen);
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    auto be32 = [](uint32_t v, uint8_t* o) {
        o[0] = static_cast<uint8_t>(v >> 24), o[1] = static_cast<uint8_t>(v >> 16), o[2] = static_cast<uint8_t>(v >> 8),
        o[3] = static_cast<uint8_t>(v);
    };
    auto chunk = [&](const char* type, const uint8_t* data, uint32_t n) {
        uint8_t head[8];
        be32(n, head);
        std::memcpy(head + 4, type, 4);
        std::fwrite(head, 1, 8, f);
        if (n) std::fwrite(data, 1, n, f);
        uLong crc = crc32(0, reinterpret_cast<const Bytef*>(type), 4);
        if (n) crc = crc32(crc, data, n);
        uint8_t c[4];
        be32(static_cast<uint32_t>(crc), c);
        std::fwrite(c, 1, 4, f);
    };
    static const uint8_t sig[8] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    std::fwrite(sig, 1, 8, f);
    uint8_t ihdr[13];
    be32(static_cast<uint32_t>(w), ihdr);
    be32(static_cast<uint32_t>(h), ihdr + 4);
    ihdr[8] = 8, ihdr[9] = 6, ihdr[10] = 0, ihdr[11] = 0, ihdr[12] = 0;  // 8 bits, RGBA
    chunk("IHDR", ihdr, 13);
    chunk("IDAT", z.data(), static_cast<uint32_t>(z.size()));
    chunk("IEND", nullptr, 0);
    return std::fclose(f) == 0;
}

}  // namespace harness
