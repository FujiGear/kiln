// SPDX-License-Identifier: MIT
// native_gate.h: a native mod's Gate generation from native.json "gate" (DESIGN 3.3 row 4).
//   native/core/tests/test-native-gate.sh
#include <cstdio>
#include <string>

#include "native_gate.h"

namespace {
int g_fail = 0, g_pass = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    ok ? ++g_pass : ++g_fail;
}
}  // namespace

int main() {
    using kiln::native_mods::gate_generation;
    using nlohmann::json;
    std::string why;
    check(gate_generation(json::parse(R"({"id":"x"})"), &why) == -1 && why.empty(), "no \"gate\": not declared (generation 0 as before)");
    check(gate_generation(json::parse(R"({"gate":1})"), &why) == 1 && why.empty(), "\"gate\": 1 -> generation 1");
    check(gate_generation(json::parse(R"({"gate":0})"), &why) == 0 && why.empty(), "\"gate\": 0 -> generation 0, declared");
    check(gate_generation(json::parse(R"({"gate":2})"), &why) == -1 && !why.empty(), "\"gate\": 2 -> not taken, said why");
    check(gate_generation(json::parse(R"({"gate":"1"})"), &why) == -1 && !why.empty(), "\"gate\": \"1\" (a string) -> not taken");
    check(gate_generation(json::parse(R"({"gate":true})"), &why) == -1 && !why.empty(), "\"gate\": true -> not taken");
    check(gate_generation(json::parse(R"({"gate":null})"), &why) == -1 && why.empty(), "\"gate\": null -> not declared");
    check(gate_generation(json::parse("[]"), nullptr) == -1, "not an object -> not declared");
    std::printf("native_gate_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
