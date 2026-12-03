// SPDX-License-Identifier: MIT
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include "nlohmann/json.hpp"
#include "../transform_layout.h"
#include "../gate_frame.h"
#include "ai_target_builds.h"

namespace {
int checks = 0, failures = 0;
void check(bool ok, const char* why) {
    ++checks;
    if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s\n", why); }
}
aibuilds::Build load(const std::filesystem::path& path) {
    std::ifstream in(path);
    nlohmann::json doc; in >> doc;
    aibuilds::Build result;
    for (const auto& t : doc.at("types")) {
        aibuilds::Node node{t.at("qualifiedName"), t.at("kind").get<uint8_t>(), t.at("size"), t.value("inner", ""), {}};
        if (t.contains("fields")) for (const auto& f : t.at("fields"))
            node.fields.push_back({f.at("name"), f.at("offset"), f.at("type")});
        result.add(std::move(node));
    }
    return result;
}
void historical(aibuilds::Build build) {
    const auto* api = aibuilds::serve(build);
    std::string why;
    check(kw::read_transform_source(api, "keen::ecs::CurrentTransform", "transform", kw::kTransformMinSize,
                                    &kw::g_transform_source, &why), "current transform resolves");
    check(kw::read_transform_source(api, "keen::ecs::Teleport", "targetTransform", 56,
                                    &kw::g_teleport_source, &why), "teleport transform resolves");
    for (const auto* s : {&kw::g_transform_source, &kw::g_teleport_source}) {
        check(s->position[0] == 0 && s->position[1] == 8 && s->position[2] == 16 && s->rotation == 24 && s->scale == 40,
              "all moved transform values equal their historical literals");
    }
    uint8_t bytes[64]{};
    int64_t fixed[] = {int64_t{1} << 32, int64_t{2} << 32, int64_t{3} << 32};
    float quat[] = {0, 0, 0, 1}, scale[] = {2, 3, 4};
    std::memcpy(bytes, fixed, sizeof fixed);
    std::memcpy(bytes + 24, quat, sizeof quat);
    std::memcpy(bytes + 40, scale, sizeof scale);
    KilnTransform decoded{};
    check(kw::transform_decode(bytes, sizeof bytes, &decoded) && decoded.position.x == 1 && decoded.position.y == 2 &&
          decoded.position.z == 3 && decoded.rotation[3] == 1 && decoded.scale[0] == 2 && decoded.scale[2] == 4,
          "historical transform decodes byte-for-byte");
    double value = 0;
    check(kw::gateframe::field_set(bytes, sizeof bytes, kw::gateframe::kScaleY, 7) &&
          kw::gateframe::field_get(bytes, sizeof bytes, kw::gateframe::kScaleY, &value) && value == 7,
          "scale writes use the reflected address");
    auto* wt = build.find("keen::WorldTransform");
    for (auto& f : wt->fields) if (f.name == "orientation") f.name = "lostOrientation";
    check(!kw::read_transform_source(api, "keen::ecs::CurrentTransform", "transform", kw::kTransformMinSize,
                                    &kw::g_transform_source, &why) && !why.empty(), "lost orientation refuses with a reason");
    check(!kw::transform_decode(bytes, sizeof bytes, &decoded), "lost orientation refuses whole-transform decode");
    KilnVec3 position{};
    check(kw::transform_position(bytes, sizeof bytes, &position) && position.x == 1 &&
          kw::gateframe::field_set(bytes, sizeof bytes, kw::gateframe::kScaleY, 9),
          "lost orientation leaves unrelated position reads and scale writes unchanged");
    // teleport_init() needs both sources complete: no Teleport payload is written with a rotation that was not read
    check(!kw::read_transform_source(api, "keen::ecs::Teleport", "targetTransform", 56, &kw::g_teleport_source, &why) &&
          !kw::g_teleport_source.complete(80) && !kw::g_transform_source.complete(kw::kTransformMinSize) &&
          kw::g_teleport_source.positions(56),
          "lost orientation holds teleport, not position reads");
    for (auto& f : wt->fields) if (f.name == "scale") f.name = "lostScale";
    check(!kw::read_transform_source(api, "keen::ecs::CurrentTransform", "transform", kw::kTransformMinSize,
                                    &kw::g_transform_source, &why), "lost scale refuses with a reason");
    check(!kw::gateframe::field_set(bytes, sizeof bytes, kw::gateframe::kScaleX, 0) &&
          kw::gateframe::field_get(bytes, sizeof bytes, kw::gateframe::kPosX, &value) && value == 1,
          "lost scale refuses only scale writes, not position reads");
}
}
int main(int argc, char** argv) {
    uint8_t bytes[64]{};
    KilnTransform value{};
    check(!kw::transform_decode(bytes, sizeof bytes, &value), "missing transform source must refuse decoding, not use historical offsets");
    if (argc != 2) return 2;
    const std::filesystem::path types(argv[1]);
    const std::set<int> builds{26430625, 27054636, 27063612, 27093864, 26430253, 27054986, 27094742};
    std::set<int> seen;
    for (const auto* side : {"client", "server"}) for (const auto& entry : std::filesystem::directory_iterator(types / side)) {
        if (entry.path().extension() != ".json") continue;
        std::ifstream in(types.parent_path() / "builds" / side / entry.path().filename());
        nlohmann::json record; in >> record;
        const int build = record.value("steam_build", 0);
        if (!builds.count(build)) continue;
        historical(load(entry.path()));
        seen.insert(build);
        std::printf("PASS %s-%d: historical values and narrow missing-field refusals\n", side, build);
    }
    check(seen == builds, "all seven supported builds checked");
    std::printf("transform source: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
