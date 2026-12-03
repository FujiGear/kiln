// SPDX-License-Identifier: MIT
// Sparse PE fixtures for fake cores. These are never executable programs and
// are never run.
#pragma once
#include "identity.h"
#include "profiles.g.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <unistd.h>

inline const kiln::engine::Profile* kiln_test_image_profile = nullptr;
inline void kiln_test_set_profile(const kiln::engine::ImageFacts& image) {
    kiln_test_image_profile = nullptr;
    for (const auto& p : kiln::engine::generated::kProfiles)
        if (image.sha256 == p.sha256)
            kiln_test_image_profile = &p;
}
inline std::filesystem::path kiln_test_image_directory(const kiln::engine::Profile& p) {
    struct Fixtures {
        std::filesystem::path root =
            std::filesystem::temp_directory_path() / ("kiln-profile-image-" + std::to_string(getpid()));
        ~Fixtures() {
            std::error_code ec;
            std::filesystem::remove_all(root, ec);
        }
    };
    static Fixtures fixtures;
    const auto dir = fixtures.root / p.id, file = dir / p.target;
    if (std::filesystem::exists(file))
        return dir;
    std::filesystem::create_directories(dir);
    std::fstream out(file, std::ios::binary | std::ios::out | std::ios::in | std::ios::trunc);
    auto put = [&](std::uint64_t at, std::uint64_t n, std::size_t bytes) {
        out.seekp(static_cast<std::streamoff>(at));
        for (std::size_t i = 0; i < bytes; ++i)
            out.put(static_cast<char>((n >> (8 * i)) & 255));
    };
    const auto& l = p.layout;
    std::uint64_t rdata = p.size_of_image;
    for (const auto rva : {l.root_vtable, l.client_vtable, l.controller_vtable})
        if (rva)
            rdata = std::min<std::uint64_t>(rdata, rva);
    auto data = std::min({l.write.registry_lock, l.write.registry_count, l.write.registry_entries});
    if (l.root_rva)
        data = std::min(data, l.root_rva);
    const auto pdata = p.size_of_image - 4096;
    std::set<std::uint32_t> starts;
    for (const auto rva :
         {l.write.tracker, l.write.callback, l.resource_write.callback, l.resource.resource_service_id_callback_rva,
          l.resource.resource_service_handle_callback_rva})
        if (rva)
            starts.insert(static_cast<std::uint32_t>(rva));
    for (std::size_t i = 0; i < p.leaf_count; ++i) {
        const auto& leaf = p.leaves[i];
        const std::string key = leaf.key;
        if (key.starts_with("systemDependencyLayout.") && key.ends_with("Rva"))
            starts.insert(static_cast<std::uint32_t>(leaf.value));
    }
    put(0, 0x5a4d, 2);
    put(0x3c, 0x80, 4);
    put(0x80, 0x4550, 4);
    put(0x84, 0x8664, 2);
    put(0x86, 4, 2);
    put(0x88, p.timestamp, 4);
    put(0x94, 0xf0, 2);
    put(0x98, 0x20b, 2);
    put(0x98 + 24, 0x140000000ull, 8);
    put(0x98 + 56, p.size_of_image, 4);
    std::size_t section = 0;
    auto sec = [&](const char* name, std::uint64_t rva, std::uint64_t bytes) {
        const auto at = 0x98 + 0xf0 + section++ * 40;
        out.seekp(static_cast<std::streamoff>(at));
        out.write(name, std::char_traits<char>::length(name));
        put(at + 8, bytes, 4);
        put(at + 12, rva, 4);
        put(at + 16, bytes, 4);
        put(at + 20, rva, 4);
    };
    sec(".text", 4096, rdata - 4096);
    sec(".rdata", rdata, data - rdata);
    sec(".data", data, pdata - data);
    sec(".pdata", pdata, starts.size() * 12);
    std::size_t i = 0;
    for (const auto start : starts) {
        put(pdata + i++ * 12, start, 4);
    }
    for (const auto rva : {l.root_vtable, l.client_vtable, l.controller_vtable})
        if (rva)
            put(rva, 0x140000000ull + l.write.callback, 8);
    out.seekp(static_cast<std::streamoff>(l.write.tracker));
    out.write(reinterpret_cast<const char*>(l.write.tracker_bytes.data()), l.write.tracker_bytes.size());
    put(p.size_of_image - 1, 0, 1);
    if (!out)
        throw std::runtime_error("cannot write sparse profile fixture");
    return dir;
}
