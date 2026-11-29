// SPDX-License-Identifier: MIT
// registry.json's "assets" member (registry/assets_section.h, review of G12). The splice puts kiln.assets' registry into the
// stage's report text without parsing it; Refresh decides when kiln.content writes the file again because the asset registry
// changed after the last report: a Gate override, an Assets call in OnLoad or a retexture after resources-ready moved
// kiln.assets' generation, and a start where no mod uses the registry writes no later report at all.
#include <cstdio>
#include <string>

#include "assets_section.h"

namespace {
int g_pass = 0, g_fail = 0;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    ++(ok ? g_pass : g_fail);
}
}  // namespace

int main() {
    namespace as = kc::registry::assets_section;
    std::puts("-- splice");
    check(as::splice("{\"a\": 1\n}\n", "{\"format\":1}") == "{\"a\": 1\n,\"assets\":{\"format\":1}}\n", "after the last member");
    check(as::splice("{}", " {\"format\":1}") == "{\"assets\": {\"format\":1}}", "into an empty report");
    check(as::splice("{\"a\": 1}", "[]") == "{\"a\": 1}" && as::splice("{\"a\": 1}", "") == "{\"a\": 1}" &&
              as::splice("no report", "{}") == "no report",
          "rows that are no object, or a text with no brace: unchanged");

    std::puts("-- when registry.json is written again for the asset registry");
    as::Refresh r(2000);
    check(!r.due(0, false, 7), "before the start's report: never (the start's write splices the registry itself)");
    r.written(7);  // the start's report, with generation 7
    check(!r.due(2000, true, 7), "the file has the registry's generation: nothing to write");
    check(r.due(4000, true, 8), "a layer changed after the report (generation 8): due");
    r.posted();
    check(!r.due(6000, true, 9), "a rewrite is waiting: not posted again");
    r.written(9);
    r.done();
    check(!r.due(8000, true, 9), "written with the newest generation: nothing");
    check(!r.due(8001, true, 10), "looked at once per 2 s at most (a change is seen at the next look)");
    check(r.due(10000, true, 10), "and then due");
    r.posted();
    r.written(10);  // the rewrite lands
    r.written(8);   // an older text lands after it (a live report built before the change): the file is behind again
    r.done();
    check(r.due(12000, true, 10) && r.in_file() == 8, "an older text that landed last is seen and written again");
    check(!as::Refresh().due(0, true, 0), "no kiln.assets registry (generation 0): never");

    std::printf("assets-section: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
