// SPDX-License-Identifier: MIT
// sigdb::feature_problem on the real resolver (the test PE of sigdisk_test.cpp): which symbol or constant of a feature
// did not resolve, in the feature list's order, with sigdb's own text. Run by test-caps.sh.
#ifndef _WIN32
#define __try try
#define __except(x) catch (...)
#endif
#include <algorithm>
#define main sigdisk_helpers_main
#include "sigdisk_test.cpp"
#undef main
#include "../src/sigdb.cpp"

namespace kiln {
ImageInfo test_image;
const ImageInfo& image() { return test_image; }
const Paths& paths() { static Paths p; return p; }  // sigdb names a foreign module's file relative to paths().game
bool build_verified(uint32_t, const std::string&, std::string*) { return true; }  // config.cpp's (sigdb::init_code asks it, since the in-place fix)
double now_ms() { return 0; }
std::string to_utf8(std::wstring_view w) { return std::string(w.begin(), w.end()); }
namespace log {
void writef(int, const char*, const char*, ...) {}
}
}  // namespace kiln

namespace {

// The test PE "loaded" at another base, as sigdb_runtime_test.cpp does it.
struct Loaded {
    TestPe pe;
    std::vector<uint8_t> live;
    Loaded() : live(0x3040, 0) {
        pe::FileText ft;
        std::string err;
        if (!pe::parse_file_text(pe.file.data(), pe.file.size(), ft, err)) std::abort();
        std::vector<uint8_t> text(ft.text_vsize, 0);
        std::memcpy(text.data(), pe.file.data() + ft.text_raw, ft.file_bytes());
        pe::relocate_text(text.data(), text.size(), ft, reinterpret_cast<uintptr_t>(live.data()));
        std::memcpy(live.data() + ft.text_rva, text.data(), text.size());
        auto& img = kiln::test_image;
        img = {};
        img.base = reinterpret_cast<uintptr_t>(live.data());
        img.size = ft.size_of_image;
        img.text = live.data() + ft.text_rva;
        img.text_size = ft.text_vsize;
        img.timestamp = ft.timestamp;
        img.file = pe.file.data();
        img.file_size = pe.file.size();
        sigdb::g_code = {};
    }
};

void write(const std::filesystem::path& file, const char* text) {
    std::ofstream out(file);
    out << text;
}

struct Problem {
    bool found = false;
    std::string name, text;
    bool constant = false;
};

Problem problem(std::string_view feature) {
    Problem p;
    p.constant = true;  // so a call that leaves it alone is seen
    p.found = sigdb::feature_problem(feature, &p.name, &p.text, &p.constant);
    return p;
}

void core_qualification(const std::filesystem::path& dir);
void record_qualification(const std::filesystem::path& dir);

void core_features(const std::filesystem::path& dir) {
    Loaded x;
    const auto a = dir / "problem-a.json", b = dir / "problem-b.json";
    write(a, R"({"format":1,
      "symbols":{
        "root":{"find":[{"pattern":"48 B8 ?? ?? ?? ?? ?? ?? ?? ?? E8 {helper:rel32}"}]},
        "tail":{"find":[{"pattern":"8B 81 {field:d32} C3"}]},
        "broken":{"find":[{"pattern":"48 B8 ?? ?? ?? ?? ?? ?? ?? ?? E9"}]},
        "alsobroken":{"find":[{"pattern":"0F 0B 0F 0B"}]}
      },
      "constants":{"field2":{"min_votes":2}},
      "features":{
        "f.ok":{"symbols":["root","tail","helper"],"constants":["field"]},
        "f.broken":{"symbols":["root","broken","alsobroken"]},
        "f.order":{"symbols":["root","alsobroken","broken"]},
        "f.const":{"symbols":["root"],"constants":["field","field2"]},
        "f.symfirst":{"symbols":["broken"],"constants":["field2"]},
        "f.undef":{"symbols":["ghost"]},
        "f.undefconst":{"constants":["nothere"]},
        "f.dup":{"symbols":["root"]}
      }})");
    // A second definitions file (server.d/*.json) that defines f.dup again: resolve() keeps the last definition.
    write(b, R"({"format":1,"symbols":{},"features":{"f.dup":{"symbols":["broken"]}}})");
    sigdb::g_core = sigdb::Resolver();
    CHECK(sigdb::g_core.load(a, "") && sigdb::g_core.load(b, ""), "problem: definitions load");
    sigdb::g_core.resolve();

    CHECK(sigdb::feature("f.ok") && !problem("f.ok").found, "problem: a resolved feature has no problem");
    Problem p = problem("f.broken");
    CHECK(p.found && p.name == "broken" && !p.constant && p.text == "broken.find[0]: 0 matches",
          "problem: the first unresolved symbol, with sigdb's text (%s: %s)", p.name.c_str(), p.text.c_str());
    p = problem("f.order");
    CHECK(p.found && p.name == "alsobroken", "problem: the list's order decides, not the name's (%s)", p.name.c_str());
    p = problem("f.const");
    CHECK(p.found && p.name == "field2" && p.constant && p.text == "0 captures, need 2",
          "problem: no symbol failed, so the first unresolved constant (%s: %s)", p.name.c_str(), p.text.c_str());
    p = problem("f.symfirst");
    CHECK(p.found && p.name == "broken" && !p.constant, "problem: symbols come before constants (%s)", p.name.c_str());
    p = problem("f.undef");
    CHECK(p.found && p.name == "ghost" && p.text == "not defined", "problem: a symbol no definition has (%s)",
          p.text.c_str());
    p = problem("f.undefconst");
    CHECK(p.found && p.name == "nothere" && p.constant && p.text == "not defined",
          "problem: a constant no definition has (%s)", p.text.c_str());
    p = problem("f.dup");
    CHECK(!sigdb::feature("f.dup") && p.found && p.name == "broken",
          "problem: a feature defined twice is judged by its last definition, as feature() is (%s)", p.name.c_str());
    p = problem("no.such.feature");
    CHECK(!p.found && p.constant && p.name.empty(), "problem: an unknown feature is no problem and leaves out alone");
    CHECK(sigdb::feature_problem("f.broken", nullptr, nullptr, nullptr), "problem: every out pointer is optional");
    std::filesystem::remove(a);
    std::filesystem::remove(b);
    sigdb::g_core = sigdb::Resolver();
    core_qualification(dir);
}

// sigdb::qualified (since 0.2.0-dev.32.6): a feature's measured-build qualification is data in its definition: the
// builds (exe SHA-256) it was measured on, each with its constants' measured values. The running exe must be one of
// them and each value must be the resolved one; a missing or malformed qualification qualifies nothing, never a load
// error; signatures alone (the feature resolving) never qualify a build.
// Runs inside core_features' Loaded (the code view is made once per process).
void core_qualification(const std::filesystem::path& dir) {
    const std::string mine(64, 'a'), other(64, 'b');
    kiln::test_image.sha256 = mine;
    const auto a = dir / "qualified-a.json";
    const std::string text = R"({"format":1,
      "symbols":{"tail":{"find":[{"pattern":"8B 81 {field:d32} C3"}]}},
      "features":{
        "q.ok":{"symbols":["tail"],"constants":["field"],"qualification":{"side":"server","level":"static",
          "builds":[{"exe_sha256":")" + other + R"(","steam_build":2,"constants":{"field":4}},
                    {"exe_sha256":")" + mine + R"(","steam_build":1,"constants":{"field":4660}}]}},
        "q.value":{"symbols":["tail"],"constants":["field"],"qualification":{"builds":[
          {"exe_sha256":")" + mine + R"(","steam_build":1,"constants":{"field":4661}}]}},
        "q.unresolved":{"symbols":["tail"],"qualification":{"builds":[
          {"exe_sha256":")" + mine + R"(","constants":{"nothere":1}}]}},
        "q.other":{"symbols":["tail"],"qualification":{"builds":[{"exe_sha256":")" + other + R"(","steam_build":27054636},
          {"exe_sha256":")" + other.substr(0, 63) + R"(c","steam_build":26430625}]}},
        "q.single":{"symbols":["tail"],"qualification":{"side":"client","exe_sha256":")" + mine + R"(","steam_build":1}},
        "q.none":{"symbols":["tail"]},
        "q.malformed":{"symbols":["tail"],"qualification":{"builds":[{"exe_sha256":")" + mine + R"(","constants":{"field":"0x1234"}}]}},
        "q.badsha":{"symbols":["tail"],"qualification":{"builds":[{"exe_sha256":")" + std::string(64, 'A') + R"("}]}},
        "q.notlist":{"symbols":["tail"],"qualification":{"builds":{"exe_sha256":")" + mine + R"("}}}
      }})";
    write(a, text.c_str());
    sigdb::g_core = sigdb::Resolver();
    CHECK(sigdb::g_core.load(a, ""), "qualified: definitions with qualifications load (a malformed one is no load error)");
    sigdb::g_core.resolve();
    std::string why = "unset";
    CHECK(sigdb::feature("q.ok") && sigdb::qualified("q.ok", &why) && why == "unset",
          "qualified: the running exe is a measured build and its constant resolved to the measured value");
    CHECK(sigdb::feature("q.value") && !sigdb::qualified("q.value", &why) &&
              why == "field is 0x1234, not the 0x1235 measured on this build",
          "qualified: a constant that resolved to another value than this build's measured one (%s)", why.c_str());
    CHECK(!sigdb::qualified("q.unresolved", &why) && why == "nothere did not resolve",
          "qualified: a measured constant that did not resolve (%s)", why.c_str());
    CHECK(sigdb::feature("q.other") && !sigdb::qualified("q.other", &why) &&
              why == "q.other is measured on game builds 27054636, 26430625 only; this game is another build",
          "qualified: signatures alone never qualify another build (%s)", why.c_str());
    CHECK(sigdb::qualified("q.single", &why), "qualified: the one-build form (exe_sha256, no measured values)");
    CHECK(sigdb::feature("q.none") && !sigdb::qualified("q.none", &why) && why == "q.none names no build it was measured on",
          "qualified: a feature without a qualification is not qualified (%s)", why.c_str());
    for (const char* f : {"q.malformed", "q.badsha", "q.notlist"}) {
        CHECK(sigdb::feature(f) && !sigdb::qualified(f, &why) && why == std::string(f) + "'s measured-build qualification is malformed",
              "qualified: %s qualifies no build (%s)", f, why.c_str());
    }
    // since 0.2.0-dev.32.15 a name no feature has may still be qualified by the build record: the text says that
    CHECK(!sigdb::qualified("no.such.feature", &why) &&
              why == "no.such.feature is not qualified on this game build (its build record does not list it)",
          "qualified: an unknown feature (%s)", why.c_str());
    CHECK(!sigdb::qualified("q.value", nullptr) && sigdb::qualified("q.ok", nullptr), "qualified: why is optional");
    // the name a service asks through KilnApi.feature: on, not held and qualified
    CHECK(sigdb::feature("qualified/q.ok") && !sigdb::feature("qualified/q.value") && !sigdb::feature("qualified/q.other") &&
              !sigdb::feature("qualified/q.none") && !sigdb::feature("qualified/no.such.feature") &&
              !sigdb::feature("qualified/qualified/q.ok") && !sigdb::feature("qualified/"),
          "qualified: feature(qualified/<feature>) is the feature on and qualified");
    const auto listed = sigdb::features();
    CHECK(std::find(listed.begin(), listed.end(), "qualified/q.ok") == listed.end(),
          "qualified: qualified/<feature> is no feature of its own (not listed)");
    sigdb::set_holds({{"q.ok", "test", false}});
    CHECK(!sigdb::feature("qualified/q.ok") && sigdb::qualified("q.ok", nullptr),
          "qualified: a held feature is off under qualified/ too (the qualification itself is data, unchanged)");
    sigdb::set_holds({});
    kiln::test_image.sha256 = other;
    CHECK(!sigdb::qualified("q.ok", &why) && why == "field is 0x1234, not the 0x4 measured on this build",
          "qualified: each build's own values, never another build's (%s)", why.c_str());
    kiln::test_image.sha256 = mine;
    // unresolved: a qualified build whose feature did not resolve stays off
    const auto u = dir / "qualified-u.json";
    write(u, (R"({"format":1,"symbols":{"gone":{"find":[{"pattern":"0F 0B 0F 0B"}]}},"features":{"q.gone":{"symbols":["gone"],
      "qualification":{"builds":[{"exe_sha256":")" + mine + R"("}]}}}})").c_str());
    sigdb::g_core = sigdb::Resolver();
    CHECK(sigdb::g_core.load(u, ""), "qualified: second definitions load");
    sigdb::g_core.resolve();
    CHECK(sigdb::qualified("q.gone", nullptr) && !sigdb::feature("qualified/q.gone"),
          "qualified: qualified/<feature> is off when the feature did not resolve on a measured build");
    std::filesystem::remove(u);
    std::filesystem::remove(a);
    sigdb::g_core = sigdb::Resolver();
    record_qualification(dir);
}

// The build record's "qualified" (config.h build_qualifications, since 0.2.0-dev.32.15): what the record of the running
// exe qualifies, as data, each with the values it holds with (a peer build, a data digest). qualified/<name> answers a
// name that is no feature from the record alone; qualified/<name>/<value> also needs that value in its "with" list,
// exactly. A feature the record qualifies is qualified as if its definition listed this build, and qualified/<feature>
// still needs it on and not held. The record never turns a feature on, and nothing else of sigdb changes.
void record_qualification(const std::filesystem::path& dir) {
    const std::string mine(64, 'a'), other(64, 'b');
    kiln::test_image.sha256 = mine;
    const auto a = dir / "qualified-r.json";
    write(a, (R"({"format":1,
      "symbols":{"tail":{"find":[{"pattern":"8B 81 {field:d32} C3"}]},"gone":{"find":[{"pattern":"0F 0B 0F 0B"}]}},
      "features":{"r.feature":{"symbols":["tail"]},"r.gone":{"symbols":["gone"]},
        "r.defined":{"symbols":["tail"],"qualification":{"exe_sha256":")" + other + R"("}},
        "r.measured":{"symbols":["tail"],"constants":["field"],"qualification":{"builds":[
          {"exe_sha256":")" + mine + R"(","constants":{"field":4661}}]}},
        "r.measured_ok":{"symbols":["tail"],"constants":["field"],"qualification":{"builds":[
          {"exe_sha256":")" + other + R"(","constants":{"field":4661}},{"exe_sha256":")" + mine + R"(","constants":{"field":4660}}]}}}})").c_str());
    sigdb::g_core = sigdb::Resolver();
    CHECK(sigdb::g_core.load(a, ""), "record qualified: definitions load");
    sigdb::g_core.resolve();
    std::string why;
    CHECK(!sigdb::feature("qualified/tools.thing") && !sigdb::qualified("tools.thing", &why) &&
              why == "tools.thing is not qualified on this game build (its build record does not list it)",
          "record qualified: before any record, a name no feature has is not qualified (%s)", why.c_str());
    CHECK(sigdb::feature("r.feature") && !sigdb::feature("qualified/r.feature") && !sigdb::qualified("r.feature", &why) &&
              why == "r.feature names no build it was measured on",
          "record qualified: a feature neither its definition nor the record qualifies (%s)", why.c_str());
    sigdb::set_qualifications({{"tools.thing", "lab", {}},
                               {"markers.pair", "static", {std::string(64, 'c') + "/" + std::string(64, 'd'), "c2/d1"}},
                               {"r.feature", "static", {}},
                               {"r.gone", "lab", {}},
                               {"r.defined", "static", {}},
                               {"r.measured", "lab", {}},
                               {"r.measured_ok", "lab", {}}});
    why = "unset";
    CHECK(sigdb::feature("qualified/tools.thing") && sigdb::qualified("tools.thing", &why) && why == "unset",
          "record qualified: a name the record lists is qualified, also when no feature has that name");
    CHECK(!sigdb::feature("tools.thing") && !sigdb::feature("markers.pair"),
          "record qualified: a record qualification is no feature of its own");
    const std::string pair = std::string(64, 'c') + "/" + std::string(64, 'd');
    CHECK(sigdb::feature("qualified/markers.pair") && sigdb::feature("qualified/markers.pair/" + pair) &&
              sigdb::feature("qualified/markers.pair/c2/d1"),
          "record qualified: qualified/<name>/<value> for each value of its \"with\" list");
    CHECK(!sigdb::feature("qualified/markers.pair/c2/d2") && !sigdb::feature("qualified/markers.pair/c2") &&
              !sigdb::feature("qualified/markers.pair/c2/d1/") && !sigdb::feature("qualified/markers.pair/") &&
              !sigdb::feature("qualified/markers.pair/" + std::string(64, 'c')) &&
              !sigdb::feature("qualified/tools.thing/c2/d1"),
          "record qualified: a value the list does not have, exactly, is not qualified (no prefix, no empty value)");
    CHECK(!sigdb::feature("qualified/other.name") && !sigdb::qualified("other.name", &why) &&
              why == "other.name is not qualified on this game build (its build record does not list it)",
          "record qualified: a name the record does not list (%s)", why.c_str());
    CHECK(sigdb::feature("qualified/r.feature") && sigdb::qualified("r.feature", nullptr),
          "record qualified: the record qualifies a feature whose definition names no build");
    CHECK(sigdb::feature("qualified/r.defined") && sigdb::qualified("r.defined", nullptr),
          "record qualified: the record qualifies a feature whose definition lists only other builds");
    CHECK(!sigdb::feature("r.gone") && sigdb::qualified("r.gone", nullptr) && !sigdb::feature("qualified/r.gone"),
          "record qualified: a qualified feature that did not resolve stays off under qualified/");
    // a definition that lists this exe with measured values: they still have to hold, whatever the record says
    why = "unset";
    CHECK(sigdb::feature("r.measured") && !sigdb::qualified("r.measured", &why) &&
              why == "field is 0x1234, not the 0x1235 measured on this build" && !sigdb::feature("qualified/r.measured"),
          "record qualified: the record never overrides a value measured on this exe (%s)", why.c_str());
    CHECK(sigdb::feature("qualified/r.measured_ok") && sigdb::qualified("r.measured_ok", nullptr),
          "record qualified: a value measured on this exe that holds: qualified");
    sigdb::set_holds({{"r.feature", "test", false}});
    CHECK(!sigdb::feature("qualified/r.feature") && sigdb::qualified("r.feature", nullptr),
          "record qualified: a held feature stays off under qualified/ whatever the record qualifies");
    sigdb::set_holds({});
    CHECK(!sigdb::feature("qualified/qualified/tools.thing") && !sigdb::feature("qualified/") &&
              !sigdb::feature("qualified//c2/d1"),
          "record qualified: no nested or empty names");
    const auto listed = sigdb::features();
    CHECK(std::find(listed.begin(), listed.end(), "tools.thing") == listed.end() &&
              std::find(listed.begin(), listed.end(), "qualified/tools.thing") == listed.end(),
          "record qualified: not listed as features");
    const auto failed = sigdb::failed_features();
    CHECK(std::find(failed.begin(), failed.end(), "tools.thing") == failed.end(),
          "record qualified: not listed as failed features either");
    // the report lists them, with their values
    const auto report = dir / "qualified-report.json";
    sigdb::write_report(report);
    {
        std::ifstream in(report);
        const auto doc = nlohmann::json::parse(in);
        CHECK(doc.contains("qualified") && doc["qualified"].size() == 7 && doc["qualified"]["tools.thing"]["level"] == "lab" &&
                  doc["qualified"]["markers.pair"]["with"].size() == 2 && !doc["qualified"]["tools.thing"].contains("with"),
              "record qualified: sigdb-report.json lists them under \"qualified\" with their level and values");
    }
    std::filesystem::remove(report);
    // replaced as a whole: none
    sigdb::set_qualifications({});
    CHECK(!sigdb::feature("qualified/tools.thing") && !sigdb::feature("qualified/markers.pair/c2/d1") &&
              !sigdb::feature("qualified/r.feature") && !sigdb::feature("qualified/r.defined"),
          "record qualified: set again without them, nothing is qualified");
    // a name with a '/' is no record qualification (its value would be ambiguous)
    sigdb::set_qualifications({{"bad/name", "lab", {}}, {"ok.name", "lab", {}}});
    CHECK(!sigdb::feature("qualified/bad/name") && !sigdb::feature("qualified/bad") && sigdb::feature("qualified/ok.name"),
          "record qualified: a name with '/' qualifies nothing; the others still do");
    sigdb::set_qualifications({});
    std::filesystem::remove(a);
    sigdb::g_core = sigdb::Resolver();
}

}  // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    core_features(argv[1]);
    return g_fail ? 1 : 0;
}
