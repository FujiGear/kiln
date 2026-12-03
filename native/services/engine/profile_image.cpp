// SPDX-License-Identifier: MIT
// Portable static PE witnesses from tools/engine/validate.py. All PE field
// offsets below are PE/COFF ABI, not game layouts. Per-build addresses and
// guard bytes come only from the runtime profile.
#include "profile_image.h"
#include "services/kiln_engine.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kiln::engine {
namespace {
struct Section {
    std::string name;
    std::uint32_t rva, extent, raw, bytes, virtual_bytes = 0;
};
class Image {
  public:
    explicit Image(const std::filesystem::path& file) : stream(file, std::ios::binary) {
        if (!stream)
            throw std::runtime_error("cannot open executable for profile witnesses");
        stream.seekg(0, std::ios::end);
        const auto end = stream.tellg();
        if (end < 0)
            throw std::runtime_error("cannot read executable length");
        length = static_cast<std::uint64_t>(end);
    }
    void read(std::uint64_t at, void* out, std::size_t bytes) {
        if (at > length || bytes > length - at)
            throw std::runtime_error("truncated executable profile witness");
        stream.clear();
        stream.seekg(static_cast<std::streamoff>(at));
        stream.read(static_cast<char*>(out), static_cast<std::streamsize>(bytes));
        if (!stream)
            throw std::runtime_error("unreadable executable profile witness");
    }
    template <class T> T number(std::uint64_t at) {
        std::array<unsigned char, sizeof(T)> bytes{};
        read(at, bytes.data(), bytes.size());
        T n = 0;
        for (std::size_t i = 0; i < bytes.size(); ++i)
            n |= static_cast<T>(bytes[i]) << (i * 8);
        return n;
    }
    const Section& section(std::uint64_t rva, std::size_t bytes = 1) const {
        for (const auto& s : sections)
            if (rva >= s.rva && rva - s.rva < s.extent && bytes <= s.extent - (rva - s.rva))
                return s;
        throw std::runtime_error("profile witness outside PE sections");
    }
    void rva_read(std::uint64_t rva, void* out, std::size_t bytes) {
        const auto& s = section(rva, bytes);
        if (rva - s.rva > s.bytes || bytes > s.bytes - (rva - s.rva))
            throw std::runtime_error("unbacked profile witness");
        read(static_cast<std::uint64_t>(s.raw) + rva - s.rva, out, bytes);
    }
    std::uint64_t pointer(std::uint64_t rva) {
        std::array<unsigned char, 8> bytes{};
        rva_read(rva, bytes.data(), bytes.size());
        std::uint64_t n = 0;
        for (std::size_t i = 0; i < bytes.size(); ++i)
            n |= static_cast<std::uint64_t>(bytes[i]) << (i * 8);
        return n;
    }
    std::vector<Section> sections;

  private:
    std::ifstream stream;
    std::uint64_t length = 0;
};
std::uintptr_t leaf_rva(const Profile& p, const char* key) {
    for (std::size_t i = 0; i < p.leaf_count; ++i)
        if (std::string_view(p.leaves[i].key) == key && p.leaves[i].kind == LeafKind::U64)
            return p.leaves[i].value;
    return 0;
}
} // namespace
void validate_profile_image(const Profile& p, const std::filesystem::path& executable) {
    if (executable.filename() != p.target)
        throw std::runtime_error("profile witness target filename mismatch");
    Image image(executable);
    if (image.number<std::uint16_t>(0) != 0x5a4d)
        throw std::runtime_error("profile witness image is not MZ");
    const auto pe = image.number<std::uint32_t>(0x3c);
    const auto optional = static_cast<std::uint64_t>(pe) + 24;
    if (image.number<std::uint32_t>(pe) != 0x4550 ||
        image.number<std::uint16_t>(static_cast<std::uint64_t>(pe) + 4) != 0x8664 ||
        image.number<std::uint16_t>(optional) != 0x20b)
        throw std::runtime_error("profile witness image is not AMD64 PE32+");
    if (image.number<std::uint32_t>(static_cast<std::uint64_t>(pe) + 8) != p.timestamp ||
        image.number<std::uint32_t>(optional + 56) != p.size_of_image)
        throw std::runtime_error("profile witness PE identity mismatch");
    const auto count = image.number<std::uint16_t>(static_cast<std::uint64_t>(pe) + 6);
    const auto optional_bytes = image.number<std::uint16_t>(static_cast<std::uint64_t>(pe) + 20);
    if (!count || count > 96 || optional_bytes < 112)
        throw std::runtime_error("invalid profile witness PE headers");
    const auto base = image.number<std::uint64_t>(optional + 24);
    for (std::size_t i = 0; i < count; ++i) {
        const auto at = optional + optional_bytes + 40 * i;
        char name[9]{};
        image.read(at, name, 8);
        Section s{std::string(name), image.number<std::uint32_t>(at + 12), image.number<std::uint32_t>(at + 8),
                  image.number<std::uint32_t>(at + 20), image.number<std::uint32_t>(at + 16)};
        s.virtual_bytes = s.extent;
        s.extent = std::max(s.extent, s.bytes);
        if (s.rva > p.size_of_image || s.extent > p.size_of_image - s.rva)
            throw std::runtime_error("PE section outside profile image");
        for (const auto& other : image.sections)
            if (s.name == other.name || (s.rva < static_cast<std::uint64_t>(other.rva) + other.extent &&
                                         other.rva < static_cast<std::uint64_t>(s.rva) + s.extent))
                throw std::runtime_error("ambiguous PE profile sections");
        image.sections.push_back(std::move(s));
    }
    auto in_section = [&](std::uint64_t rva, std::size_t bytes, const char* name) {
        if (image.section(rva, bytes).name != name)
            throw std::runtime_error(std::string("profile witness not in ") + name);
    };
    std::set<std::uint32_t> starts;
    for (const auto& s : image.sections)
        if (s.name == ".pdata") {
            const auto bytes = std::min(s.virtual_bytes, s.bytes);
            if (bytes > 16u << 20 || bytes % 12)
                throw std::runtime_error("invalid profile witness .pdata extent");
            std::vector<unsigned char> records(bytes);
            image.read(s.raw, records.data(), records.size());
            for (std::size_t i = 0; i < records.size(); i += 12) {
                std::uint32_t begin = 0;
                for (std::size_t j = 0; j < 4; ++j)
                    begin |= static_cast<std::uint32_t>(records[i + j]) << (8 * j);
                if (begin)
                    starts.insert(begin);
            }
        }
    auto code = [&](std::uintptr_t rva) {
        in_section(rva, 1, ".text");
        if (!starts.contains(static_cast<std::uint32_t>(rva)))
            throw std::runtime_error("profile code witness is not a .pdata function start");
    };
    const auto& l = p.layout;
    if (l.write.tracker) {
        code(l.write.tracker);
        std::array<std::uint8_t, 33> bytes{};
        image.rva_read(l.write.tracker, bytes.data(), bytes.size());
        if (bytes != l.write.tracker_bytes)
            throw std::runtime_error("profile change tracker guard bytes disagree");
        code(l.write.callback);
        in_section(l.write.registry_lock, sizeof(std::int32_t), ".data");
        in_section(l.write.registry_count, sizeof(std::uint16_t), ".data");
        in_section(l.write.registry_entries, l.write.capacity * l.write.stride, ".data");
    }
    if (l.resource_write.callback)
        code(l.resource_write.callback);
    code(l.resource.resource_service_id_callback_rva);
    code(l.resource.resource_service_handle_callback_rva);
    for (const char* key : {"systemDependencyLayout.recordBuilderRva", "systemDependencyLayout.accessSetPackRva",
                            "systemDependencyLayout.compatibilityPredicateRva"}) {
        if (p.sections & KILN_ENGINE_SECTION_SYSTEM_DEPENDENCIES)
            code(leaf_rva(p, key));
    }
    if (l.root_rva)
        in_section(l.root_rva, sizeof(std::uintptr_t), ".data");
    for (const auto rva : {l.root_vtable, l.client_vtable, l.controller_vtable})
        if (rva) {
            in_section(rva, sizeof(std::uintptr_t), ".rdata");
            const auto target = image.pointer(rva);
            if (target < base)
                throw std::runtime_error("invalid profile vtable first slot");
            in_section(target - base, 1, ".text");
        }
}
} // namespace kiln::engine
