// SPDX-License-Identifier: MIT
// Writes an RGBA8 picture as a PNG. Rows top down, straight alpha. With zlib (run.sh links -lz when its header is there)
// the image data is compressed; without it (a runner with no zlib headers) it is written in stored deflate blocks: a valid,
// larger PNG.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#if defined(KILN_HARNESS_ZLIB)
#include <zlib.h>
#endif

namespace harness {

inline uint32_t png_crc(uint32_t crc, const uint8_t* p, size_t n) {
    static uint32_t table[256];
    static bool made = false;
    if (!made) {
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
            table[i] = c;
        }
        made = true;
    }
    crc = ~crc;
    for (size_t i = 0; i < n; ++i) crc = table[(crc ^ p[i]) & 0xff] ^ (crc >> 8);
    return ~crc;
}

// A zlib stream of stored (uncompressed) deflate blocks.
inline std::vector<uint8_t> stored_zlib(const std::vector<uint8_t>& raw) {
    std::vector<uint8_t> z{0x78, 0x01};
    size_t at = 0;
    do {
        const size_t n = std::min<size_t>(65535, raw.size() - at);
        z.push_back(at + n == raw.size() ? 1 : 0);
        z.push_back(static_cast<uint8_t>(n)), z.push_back(static_cast<uint8_t>(n >> 8));
        z.push_back(static_cast<uint8_t>(~n)), z.push_back(static_cast<uint8_t>(~n >> 8));
        z.insert(z.end(), raw.begin() + static_cast<ptrdiff_t>(at), raw.begin() + static_cast<ptrdiff_t>(at + n));
        at += n;
    } while (at < raw.size());
    uint32_t a = 1, b = 0;
    for (uint8_t c : raw) a = (a + c) % 65521, b = (b + a) % 65521;
    const uint32_t adler = b << 16 | a;
    for (int sh = 24; sh >= 0; sh -= 8) z.push_back(static_cast<uint8_t>(adler >> sh));
    return z;
}

inline bool write_png(const std::string& path, int w, int h, const uint8_t* rgba) {
    std::vector<uint8_t> raw;
    raw.reserve(static_cast<size_t>(h) * (w * 4 + 1));
    for (int y = 0; y < h; ++y) {
        raw.push_back(0);  // filter: none
        raw.insert(raw.end(), rgba + static_cast<size_t>(y) * w * 4, rgba + static_cast<size_t>(y + 1) * w * 4);
    }
#if defined(KILN_HARNESS_ZLIB)
    uLongf zlen = compressBound(static_cast<uLong>(raw.size()));
    std::vector<uint8_t> z(zlen);
    if (compress2(z.data(), &zlen, raw.data(), static_cast<uLong>(raw.size()), 6) != Z_OK) return false;
    z.resize(zlen);
#else
    const std::vector<uint8_t> z = stored_zlib(raw);
#endif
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
        uint32_t crc = png_crc(0, reinterpret_cast<const uint8_t*>(type), 4);
        if (n) crc = png_crc(crc, data, n);
        uint8_t c[4];
        be32(crc, c);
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
