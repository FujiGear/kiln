// SPDX-License-Identifier: MIT
// The offline client boot proof's host harness (client_boot_host.h, client-only step 3) on a small fixture: a reflection dump in
// kfc.py's shape, one copied resource, a regmap/common folder, and the generated schema with three of balance's boot fields made
// client-local (side client, joinedClient localOnly; no shipped registry has one yet). On the host with ASan/UBSan:
//   - each client-local boot row: read, the probe written by Kiln's real boot writer, read back, the original written back the same
//     way (the bytes are the base's again), the bytes it changed inside the field's own members (a list: its element 0 only);
//   - a shared row is not part of it; every sample says provenance client-boot; the document carries the request's identities;
//   - an identity that does not hold (the resource's bytes, the reflection's exe, the regmap/common) refuses the whole proof.
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "../../../core/src/services/boot_gamedata.h"
#include "../registry/schema_ir.h"
#include "client_boot_host.h"

namespace {
using namespace kc::registry;
namespace fs = std::filesystem;
int checks = 0;
void check(bool ok, const std::string& why) {
    if (!ok) throw std::runtime_error(why);
    ++checks;
}
const std::string kExe = std::string(64, 'c');
const char* kGuid = "82706b40-61b1-4b8f-8b23-dcec6971bda1";

std::string sha(const std::string& b) { return kiln::boot_gd::hex_of(kiln::boot_gd::sha256(b)); }
void put(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary | std::ios::trunc) << text;
}

// test::Looks {cap u32 +0, keep u32 +4, levels BlobArray<u32> +8, tail u32 +16, spare f32 +20}, 24 bytes; the list's four
// elements at 32 (its header's offset is relative to itself)
std::string resource() {
    std::string b(48, '\0');
    auto u32 = [&](size_t at, uint32_t v) { std::memcpy(b.data() + at, &v, 4); };
    u32(0, 50), u32(4, 7), u32(12, 4), u32(16, 0xdeadbeefu);
    const int32_t rel = 32 - 8;
    std::memcpy(b.data() + 8, &rel, 4);
    const float spare = 2.0f;
    std::memcpy(b.data() + 20, &spare, 4);
    for (uint32_t i = 0; i < 4; ++i) u32(32 + 4 * i, i + 1);
    return b;
}

json dump() {
    auto prim = [](const char* n, int k, int s) { return json{{"name", n}, {"kind", k}, {"size", s}, {"inner", nullptr}, {"layout", 0}}; };
    return {{"exe_sha256", kExe}, {"types", json::array({
        prim("test::u32", 6, 4), prim("test::f32", 10, 4),
        {{"name", "test::BlobArray<test::u32>"}, {"kind", 24}, {"size", 8}, {"inner", "test::u32"}},
        {{"name", "test::Base"}, {"kind", 18}, {"size", 8}, {"inner", nullptr}, {"fields", json::array({{{"name", "cap"}, {"type", "test::u32"}, {"offset", 0}},
                                                                                                    {{"name", "keep"}, {"type", "test::u32"}, {"offset", 4}}})}},
        {{"name", "test::Looks"}, {"kind", 18}, {"size", 24}, {"inner", "test::Base"}, {"fields", json::array({
            {{"name", "levels"}, {"type", "test::BlobArray<test::u32>"}, {"offset", 8}}, {{"name", "tail"}, {"type", "test::u32"}, {"offset", 16}},
            {{"name", "spare"}, {"type", "test::f32"}, {"offset", 20}}})}}})}};
}

const char* kRegmap = R"({"regmap": 1, "registry": "balance",
  "entries": {"kind": "single", "resourceType": "test::Looks", "resourceGuid": "82706b40-61b1-4b8f-8b23-dcec6971bda1", "unnamed": "balance"},
  "rows": {"levelCap": {"paths": ["cap"], "conv": "int", "read": "restart", "backend": "boot", "clientNeeds": true},
           "skillPointsPerLevel": {"paths": ["keep"], "conv": "int", "read": "restart", "backend": "boot", "clientNeeds": true},
           "altarsPerFlameLevel": {"paths": ["levels"], "conv": "list", "read": "restart", "backend": "boot", "clientNeeds": true},
           "durability.start": {"paths": ["spare"], "conv": "float", "read": "restart", "backend": "boot", "clientNeeds": true}}})";

Schema fixture_schema() {
    Schema s = generated_schema();
    for (const char* f : {"levelCap", "altarsPerFlameLevel", "durability.start"}) {
        FieldSpec& spec = s.registries.at("balance").fields.at(f);
        spec.side = "client", spec.joined_client = "localOnly";
    }
    return s;
}

// A request over the fixture written under dir; the identities as kilnctl writes them.
json request(const fs::path& dir) {
    put(dir / "refl.json", dump().dump());
    put(dir / "regmap" / "balance.json", kRegmap);
    put(dir / "resources" / "balance.bin", resource());
    std::string digest;
    {
        const std::string files = std::string("balance.json\n") + sha(kRegmap) + "\n";
        digest = sha(files);
    }
    return {{"format", 1}, {"kind", "registry-client-boot-request"}, {"side", "client"}, {"exeSha256", kExe}, {"regmapDigest", digest},
            {"archive", {{"indexSha256", std::string(64, '1')}, {"resourcesSha256", std::string(64, '2')}, {"unpatched", true}}},
            {"refl", (dir / "refl.json").string()}, {"regmap", (dir / "regmap").string()},
            {"resources", json::array({{{"guid", kGuid}, {"type", "test::Looks"}, {"part", 0}, {"file", (dir / "resources" / "balance.bin").string()},
                                        {"sha256", sha(resource())}}})}};
}

bool inside(const json& spans, const json& allowed) {
    for (const json& t : spans) {
        const uint64_t a = t[0], n = t[1];
        bool in = false;
        for (const json& s : allowed) in |= a >= s[0].get<uint64_t>() && a + n <= s[0].get<uint64_t>() + s[1].get<uint64_t>();
        if (!in) return false;
    }
    return true;
}

void proves_the_client_local_boot_rows(const fs::path& dir) {
    const Schema schema = fixture_schema();
    std::string why;
    const json req = request(dir);
    const json p = clientboot::run_request(req, schema, &why);
    check(!p.is_null(), "the fixture's proof is written: " + why);
    check(p["format"] == 1 && p["kind"] == "registry-client-boot" && p["side"] == "client" && p["exeSha256"] == kExe &&
              p["regmapDigest"] == req["regmapDigest"] && p["archive"] == req["archive"] && p["reflSha256"] == sha(dump().dump()) &&
              p["resources"][0]["sha256"] == sha(resource()),
          "the proof records the exe, regmap/common, archive, reflection and resource identities: " + p.dump().substr(0, 600));
    std::map<std::string, json> by;
    for (const json& s : p["samples"]) by[s["field"]] = s;
    check(by.size() == 3 && !by.count("balance.skillPointsPerLevel"), "the three client-local rows, nothing of the shared one: " + p["samples"].dump());
    for (const auto& [f, s] : by) {
        check(s["provenance"] == "client-boot" && !s.contains("error"), f + ": provenance client-boot, no error: " + s.dump());
        check(s["readBack"] == s["probe"] && s["probe"] != s["read"], f + ": the real writer's probe reads back: " + s.dump());
        check(s["reverted"] == true && s["bytesBefore"] == sha(resource()) && s["bytesAfter"] == s["bytesBefore"],
              f + ": written back to the base's bytes exactly: " + s.dump());
        check(!s["touched"].empty() && inside(s["touched"], s["allowed"]), f + ": only the field's own bytes changed: " + s.dump());
    }
    const json& cap = by["balance.levelCap"];
    check(cap["read"] == 50 && cap["probe"] == 51 && cap["rawBefore"] == json::array({50}) && cap["rawAfter"] == json::array({51}) &&
              cap["allowed"] == json::array({json::array({0, 4})}) && cap["entry"] == "game:balance",
          "levelCap: its member at 0..4 (a base struct's field), read 50, probe 51: " + cap.dump());
    const json& spare = by["balance.durability.start"];
    check(spare["read"] == 2.0 && spare["probe"] == 2.5 && spare["allowed"] == json::array({json::array({20, 4})}), "a float member: " + spare.dump());
    const json& levels = by["balance.altarsPerFlameLevel"];
    check(levels["read"] == json::array({1, 2, 3, 4}) && levels["probe"] == json::array({2, 2, 3, 4}) &&
              levels["allowed"] == json::array({json::array({32, 4})}) && levels["touched"] == json::array({json::array({32, 1})}),
          "a list write hits its element 0 only (the list header and the other elements keep their bytes): " + levels.dump());
    check(p["unsampled"].empty(), "every client-local row sampled: " + p["unsampled"].dump());
}

void an_identity_that_does_not_hold_refuses_the_proof(const fs::path& dir) {
    const Schema schema = fixture_schema();
    std::string why;
    json req = request(dir);
    req["resources"][0]["sha256"] = std::string(64, '0');
    check(clientboot::run_request(req, schema, &why).is_null() && why.find("not the copied resource") != std::string::npos, "the resource's bytes: " + why);
    req = request(dir);
    req["exeSha256"] = std::string(64, 'd');
    check(clientboot::run_request(req, schema, &why).is_null() && why.find("reflection dump is of exe") != std::string::npos, "the reflection's exe: " + why);
    req = request(dir);
    req["regmapDigest"] = std::string(64, 'e');
    check(clientboot::run_request(req, schema, &why).is_null() && why.find("regmap") != std::string::npos, "the regmap/common: " + why);
    req = request(dir);
    req["side"] = "server";
    check(clientboot::run_request(req, schema, &why).is_null(), "a server request");
    // the shipped schema has no client-local boot field: the proof holds nothing (it never proves a shared row)
    const json none = clientboot::run_request(request(dir), generated_schema(), &why);
    check(!none.is_null() && none["samples"].empty(), "nothing for shared rows: " + none.dump().substr(0, 300));
}

}  // namespace

int main() {
    const char* out = std::getenv("KILN_OUT");
    const fs::path dir = fs::path(out ? out : "/tmp") / "client-boot-harness-test";
    fs::remove_all(dir);
    int failed = 0;
    const std::pair<const char*, void (*)(const fs::path&)> groups[] = {{"proves_the_client_local_boot_rows", proves_the_client_local_boot_rows},
                                                                       {"an_identity_that_does_not_hold_refuses_the_proof", an_identity_that_does_not_hold_refuses_the_proof}};
    for (const auto& [name, fn] : groups) {
        try {
            fn(dir);
        } catch (const std::exception& e) {
            ++failed;
            std::printf("client-boot-harness-test: FAIL %s: %s (after %d checks)\n", name, e.what(), checks);
        }
    }
    fs::remove_all(dir);
    if (failed) {
        std::printf("client-boot-harness-test: %d group(s) failed, %d checks passed\n", failed, checks);
        return 1;
    }
    std::printf("client-boot-harness-test: %d checks passed\n", checks);
    return 0;
}
