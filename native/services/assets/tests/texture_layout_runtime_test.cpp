// SPDX-License-Identifier: MIT
// Negative provider cases for the named texture-header reads, with no game or platform headers.
#include "../texture_layout.h"
#include "texture_types_fixture.h"
#include <cstdio>

int main() {
    unsigned checks = 0, failed = 0;
    auto check = [&](bool ok, const char* what) {
        ++checks;
        if (!ok) { ++failed; std::fprintf(stderr, "FAIL %s\n", what); }
    };
    const auto saved = texture_fixture::types();
    const auto* types = texture_fixture::api();
    ka::texture_layout::Layout layout;
    std::string why;
    check(ka::texture_layout::load_layout(types, ka::texture_layout::kUiTexture, &layout, &why), "historical UI layout resolves");
    check(ka::texture_layout::load_layout(types, ka::texture_layout::kRenderTexture, &layout, &why), "historical render layout resolves");
    texture_fixture::types().erase("keen::ResourceContentReference");
    check(!ka::texture_layout::load_layout(types, ka::texture_layout::kUiTexture, &layout, &why) && why.find("reference") != std::string::npos,
          "missing nested content reference has a reason");
    texture_fixture::types() = saved;
    texture_fixture::types().at("keen::ResourceContentReference").fields[0].offset = 24;
    check(!ka::texture_layout::load_layout(types, ka::texture_layout::kUiTexture, &layout, &why), "hash beyond reference refused");
    texture_fixture::types() = saved;
    uint8_t value = 0;
    check(ka::texture_layout::enum_byte(types, "keen::TextureType", "Texture2D", &value, &why) && value == 1,
          "named Texture2D value resolves");
    texture_fixture::types().at("keen::TextureType").values[0].value = 256;
    check(!ka::texture_layout::enum_byte(types, "keen::TextureType", "Texture2D", &value, &why), "wide enum value refused");
    texture_fixture::types().at("keen::TextureType").values[0].value = -1;
    check(!ka::texture_layout::enum_byte(types, "keen::TextureType", "Texture2D", &value, &why), "negative enum value refused");
    texture_fixture::types().at("keen::TextureType").values.clear();
    check(!ka::texture_layout::enum_byte(types, "keen::TextureType", "Texture2D", &value, &why) && why.find("Texture2D") != std::string::npos,
          "missing enum entry has a reason");
    texture_fixture::types() = saved;
    texture_fixture::types().at("keen::TextureType").values.push_back({"Texture2D", 1});
    check(!ka::texture_layout::enum_byte(types, "keen::TextureType", "Texture2D", &value, &why), "duplicate enum entry refused");
    texture_fixture::types() = saved;
    auto& moved = texture_fixture::types().at("keen::UiTextureResource");
    moved.size += 16;
    for (auto& f : moved.fields) f.offset += 16;
    check(ka::texture_layout::load_layout(types, ka::texture_layout::kUiTexture, &layout, &why), "relocated client header resolves");
    std::vector<uint8_t> bytes(layout.size, 0);
    const uint32_t width = 8192, height = 16, hash[4] = {99, 2, 3, 4};
    std::memcpy(bytes.data() + layout.width, &width, sizeof width);
    std::memcpy(bytes.data() + layout.height, &height, sizeof height);
    std::memcpy(bytes.data() + layout.hash, hash, sizeof hash);
    bytes[layout.format] = 37;
    bytes[layout.levels] = 20;
    ka::texture_layout::Header header;
    check(ka::texture_layout::read_header(layout, bytes.data(), bytes.size(), &header) && header.w == width &&
              header.h == height && header.format == 37 && header.levels == 20 && !std::memcmp(header.hash, hash, sizeof hash),
          "client reader uses relocated fields without changing the retexture size or mip rules");
    check(!ka::texture_layout::read_header(layout, bytes.data(), bytes.size() - 1, &header), "truncated client header refused");
    check(!ka::texture_layout::load_layout(types, 0, &layout, &why), "unrecognised texture kind refused");
    texture_fixture::types() = saved;
    texture_fixture::types().at("keen::UiTextureResource").fields[3].offset = 56;
    check(!ka::texture_layout::load_layout(types, ka::texture_layout::kUiTexture, &layout, &why), "field past resource end refused");
    texture_fixture::types() = saved;
    texture_fixture::types().at("keen::UiTextureResource").fields.erase(
        texture_fixture::types().at("keen::UiTextureResource").fields.begin() + 3);
    check(!ka::texture_layout::load_layout(types, ka::texture_layout::kUiTexture, &layout, &why) && why.find("format") != std::string::npos,
          "missing format field has a reason");
    texture_fixture::types() = saved;
    texture_fixture::types().at("keen::UiTextureResource").fields.push_back(
        texture_fixture::types().at("keen::UiTextureResource").fields[3]);
    check(!ka::texture_layout::load_layout(types, ka::texture_layout::kUiTexture, &layout, &why), "duplicate format field refused");
    texture_fixture::types() = saved;
    texture_fixture::types().at("keen::PixelFormat").size = 4;
    check(!ka::texture_layout::load_layout(types, ka::texture_layout::kUiTexture, &layout, &why), "changed format width refused");
    texture_fixture::types() = saved;
    auto& lanes = texture_fixture::types().at("keen::uint2").fields;
    lanes[0].offset = 4;
    lanes[1].offset = 0;
    check(ka::texture_layout::load_layout(types, ka::texture_layout::kUiTexture, &layout, &why) && layout.width == 44 &&
              layout.height == 40,
          "UI width and height come from the uint2 lanes named x and y");
    texture_fixture::types().at("keen::uint2").fields.pop_back();
    check(!ka::texture_layout::load_layout(types, ka::texture_layout::kUiTexture, &layout, &why) &&
              why.find("missing field y") != std::string::npos,
          "missing uint2 height lane has a reason");
    texture_fixture::types() = saved;
    check(!ka::texture_layout::type_api(nullptr), "absent service provider refused");
    KilnApi api{};
    api.service = +[](KilnStr, uint32_t) -> const void* { return texture_fixture::api(); };
    check(ka::texture_layout::type_api(&api) == types, "valid type service accepted");
    texture_fixture::available = false;
    check(!ka::texture_layout::type_api(&api), "unloaded type service refused");
    std::printf("texture layout runtime: %u checks, %u failed\n", checks, failed);
    return failed ? 1 : 0;
}
