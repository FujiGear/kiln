// SPDX-License-Identifier: MIT
// Host test of kiln-shroudforge's check for a ShroudForge profile of exactly this game exe (src/profile_gate.h): an exe
// with no profile in the catalogs means no ShroudForge runtime, with the reason recorded. test-profile-gate.sh.
#include "profile_gate.h"

#include <chrono>
#include <cstdio>
#include <fstream>

namespace {
int failures = 0, checks = 0;
void check(bool ok, const char* what, int line) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL line %d: %s\n", line, what);
    }
}
#define CHECK(x) check((x), #x, __LINE__)

namespace fs = std::filesystem;
using ksf::profile_gate::Image;
using nlohmann::json;

void write(const fs::path& file, const std::string& text) {
    fs::create_directories(file.parent_path());
    std::ofstream(file, std::ios::binary | std::ios::trunc) << text;
}

const std::string kSha27063612 = "20f1d447dffb" + std::string(52, '1');
const std::string kSha27054636 = "9dc2f50dbc4e" + std::string(52, '2');
const std::string kShaNext = "abcdef012345" + std::string(52, '3');  // a game update nobody has a profile for yet

json resource_profile(const std::string& id, const std::string& sha, uint32_t timestamp, uint32_t size) {
    return {{"schemaVersion", 2}, {"id", id}, {"target", "enshrouded.exe"}, {"kfcFormat", 4},
            {"image", {{"sha256", sha}, {"timestamp", timestamp}, {"size", size}}},
            {"provenance", {{"status", "read-validated"}, {"resourceReadValidated", true}}}};
}
}  // namespace

int main() {
    const auto root = fs::temp_directory_path() /
                      ("kiln-sf-profile-gate-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const auto bundled = root / "kiln" / "plugins" / "shroudforge" / "profiles";
    const auto runtime = root / "shroudforge" / "runtime" / "profiles";
    write(bundled / "enshrouded" / "client" / "27063612.json",
          resource_profile("enshrouded-client-27063612", kSha27063612, 1796136902, 44548096).dump(2));
    write(bundled / "enshrouded" / "client" / "27054636.json",
          resource_profile("enshrouded-client-27054636", kSha27054636, 1796113525, 44539904).dump(2));
    const std::vector<fs::path> catalogs{runtime, bundled};

    // ---- an exe with no profile: no runtime, and the reason says why ----
    const Image next{"enshrouded.exe", kShaNext, 1796200000, 44600000};
    auto v = ksf::profile_gate::find(catalogs, next);
    CHECK(!v.exact);
    CHECK(v.profiles == 2);
    const auto reason = ksf::profile_gate::off_reason(next);
    std::printf("no profile: exact=%d after %zu profile file(s): %s\n", v.exact ? 1 : 0, v.profiles, reason.c_str());
    CHECK(reason.find("no profile for this game build") != std::string::npos);
    CHECK(reason.find("enshrouded.exe abcdef01") != std::string::npos);
    CHECK(reason.find("game starts without them") != std::string::npos);

    // ---- the exe of a build with a profile (bundled, or in ShroudForge's runtime folder) ----
    v = ksf::profile_gate::find(catalogs, {"enshrouded.exe", kSha27063612, 1796136902, 44548096});
    CHECK(v.exact);
    CHECK(v.profile_id == "enshrouded-client-27063612");
    CHECK(v.file.filename() == "27063612.json");
    CHECK(ksf::profile_gate::find({runtime}, {"enshrouded.exe", kSha27063612, 1796136902, 44548096}).exact == false);
    write(runtime / "enshrouded" / "client" / "27063612.json",
          resource_profile("enshrouded-client-27063612", kSha27063612, 1796136902, 44548096).dump());
    CHECK(ksf::profile_gate::find({runtime}, {"enshrouded.exe", kSha27063612, 1796136902, 44548096}).exact);

    // ---- what ShroudForge does not select is no profile ----
    const auto only = [&](const std::string& name, const json& profile) {
        const auto dir = root / ("case-" + name);
        write(dir / "enshrouded" / "client" / (name + ".json"), profile.dump());
        return ksf::profile_gate::find({dir}, next).exact;
    };
    const auto good = resource_profile("enshrouded-client-next", kShaNext, 1796200000, 44600000);
    CHECK(only("good", good));
    {
        auto p = good; p["image"]["timestamp"] = 1;
        CHECK(!only("timestamp", p));
        p = good; p["image"]["size"] = 4096;
        CHECK(!only("size", p));
        p = good; p["target"] = "enshrouded_server.exe";
        CHECK(!only("server-target", p));
        p = good; p["target"] = "Enshrouded.exe";  // ShroudForge compares the name as it is
        CHECK(!only("target-case", p));
        p = good; p["kfcFormat"] = 3;
        CHECK(!only("kfc3", p));
        p = good; p["provenance"]["status"] = "draft-requires-live-review";
        CHECK(!only("draft", p));
        p = good; p["provenance"]["resourceReadValidated"] = false;
        CHECK(!only("unvalidated", p));
        p = good; p["schemaVersion"] = 3;
        CHECK(!only("schema3", p));
        p = good; p["id"] = "beta_enshrouded-client-next";  // discovery's own output is never read from disk
        CHECK(!only("beta-id", p));
        p = good; p.erase("provenance");
        CHECK(!only("no-provenance", p));
        p = good; p["image"]["timestamp"] = "1796200000";
        CHECK(!only("string-timestamp", p));
        // an approved execution profile counts as ShroudForge selects it exactly
        p = good; p["schemaVersion"] = 1; p["kfcFormat"] = 4;
        p["provenance"] = {{"status", "approved"}, {"runtimeLayoutValidated", true}, {"componentMappingsValidated", true},
                           {"functionSemanticsValidated", true}, {"executableSha256", kShaNext}, {"unresolvedComponentCount", 0}};
        p["ecsLayout"] = json::object(); p["hooks"] = json::object(); p["components"] = json::array();
        CHECK(only("execution", p));
        p.erase("hooks");
        CHECK(!only("execution-no-hooks", p));
        // The bundled 1024233/1076226 profiles use SF's legacy execution format: KFC3, components, no provenance.
        // select_game_profile.cpp accepts them for their exact image; the host must not switch them off.
        p = good; p["schemaVersion"] = 1; p["kfcFormat"] = 3; p.erase("provenance");
        p["ecsLayout"] = json::object(); p["hooks"] = json::object(); p["components"] = json::array();
        CHECK(only("legacy-execution", p));
    }
    {
        const auto dir = root / "case-files";
        write(dir / "enshrouded" / "client" / "beta_next.json", good.dump());        // a beta file name
        write(dir / "mod-profiles" / "adapter.json", good.dump());                   // the native-mod adapter catalog
        write(dir / "enshrouded" / "client" / "next.json.bak", good.dump());         // not *.json
        write(dir / "enshrouded" / "client" / "broken.json", "{\"image\":{\"sha256\":\"" + kShaNext + "\"");
        v = ksf::profile_gate::find({dir}, next);
        CHECK(!v.exact);
        CHECK(v.profiles == 1);  // broken.json only: read, does not parse
    }
    // an incomplete exe identity decides nothing (plugin.cpp then keeps the start as before)
    CHECK(!ksf::profile_gate::known({"enshrouded.exe", "", 1, 1}));
    CHECK(!ksf::profile_gate::known({"enshrouded.exe", "ABCDEF" + std::string(58, '0'), 1, 1}));
    CHECK(!ksf::profile_gate::known({"", kShaNext, 1, 1}));
    CHECK(ksf::profile_gate::known(next));
    CHECK(!ksf::profile_gate::find(catalogs, {"enshrouded.exe", "", 1796136902, 44548096}).exact);
    CHECK(ksf::profile_gate::find({root / "missing"}, next).profiles == 0);

    // ---- the profile's entries that need ShroudForge's runtime ----
    const auto doc = json::parse(R"({"mods":{"shroudforge":[{"id":"sf-survival","enabled":true},{"id":"sf-off","enabled":false},
        {"id":"sf-default"},{"id":"sf-survival"},{"enabled":true}],"eml":[{"id":"eml-a"}]},"emlRuntime":["eml-a","sf-default"]})");
    const auto ids = ksf::profile_gate::needs_runtime(doc);
    CHECK((ids == std::vector<std::string>{"sf-survival", "sf-default", "eml-a"}));
    CHECK(ksf::profile_gate::needs_runtime(json::array()).empty());
    CHECK(ksf::profile_gate::needs_runtime(json::parse(R"({"mods":{"shroudforge":"x"}})")).empty());

    std::error_code ec;
    fs::remove_all(root, ec);
    std::printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
