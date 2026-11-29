// SPDX-License-Identifier: MIT
// kiln-emf's package owners (src/package_owner.h; review of G5b, coordinator 11-29): a package that is on gets its kiln.gate
// sub-owner (bind_foreign); one switched off (in the profile, or enabled=0) gets the plain core owner "emf:<id>", so kiln.gate's
// hosted_state counts it absent as a .disabled Kiln mod (its saved rows revert at load). A fake KilnApi with a fake kiln.gate.
// tests/run.sh builds it (ASan/UBSan, no game, no Wine).
#include "package_owner.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
int g_pass = 0, g_fail = 0;
void check(bool ok, const std::string& what) {
    (ok ? g_pass : g_fail)++;
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
}

std::vector<std::string> g_bound;    // "<loader>:<package>" kiln.gate bound
std::vector<std::string> g_created;  // plain core owners made
KilnOwner g_next = 100;
bool g_gate = true;

KilnResult KILN_CALL bind_foreign(KilnOwner host, KilnStr loader, KilnStr package, KilnOwner* out) {
    if (!host || !out) return KILN_ERR_INVALID_ARGUMENT;
    g_bound.push_back(std::string(loader.ptr, loader.len) + ":" + std::string(package.ptr, package.len));
    *out = ++g_next;
    return KILN_OK;
}
KilnGateApi g_gate_table{};
const void* KILN_CALL service(KilnStr name, uint32_t) {
    return g_gate && std::string(name.ptr, name.len) == KILN_GATE_SERVICE ? &g_gate_table : nullptr;
}
KilnOwner KILN_CALL owner_create(KilnStr id) {
    g_created.emplace_back(id.ptr, id.len);
    return ++g_next;
}
}  // namespace

int main() {
    g_gate_table.header.size = sizeof g_gate_table;
    g_gate_table.header.version = KILN_GATE_VERSION;
    g_gate_table.bind_foreign = &bind_foreign;
    KilnApi api{};
    api.size = sizeof api;
    api.service = &service;
    api.owner_create = &owner_create;
    const KilnOwner host = 7;

    check(!kemf::switched_off(EMF_MOD_PENDING, true) && kemf::switched_off(EMF_MOD_PENDING, false) &&
              kemf::switched_off(EMF_MOD_DISABLED, false) && kemf::switched_off(EMF_MOD_DISABLED, true),
          "switched off: off in the profile (DISABLED), or pending with its own switch enabled=0");
    check(!kemf::switched_off(EMF_MOD_FAILED, true) && !kemf::switched_off(EMF_MOD_REJECTED, true) &&
              !kemf::switched_off(EMF_MOD_LOADED, true) && !kemf::switched_off(EMF_MOD_SCRIPT, true),
          "failed, rejected, loaded and script packages are not switched off (installed: Q2 sets a failed one aside)");

    const KilnOwner on = kemf::package_owner(&api, host, "big_stacks", kemf::switched_off(EMF_MOD_PENDING, true));
    check(on && g_bound == std::vector<std::string>{"emf:big_stacks"} && g_created.empty(),
          "a package that is on: its kiln.gate sub-owner (bind_foreign), so hosted_state counts it there");

    g_bound.clear();
    const KilnOwner ini_off = kemf::package_owner(&api, host, "Herald", kemf::switched_off(EMF_MOD_PENDING, false));
    const KilnOwner profile_off = kemf::package_owner(&api, host, "raids", kemf::switched_off(EMF_MOD_DISABLED, false));
    check(ini_off && profile_off && g_bound.empty(),
          "a package switched off (enabled=0, or off in the profile) is not bound to kiln.gate: hosted_state counts it absent, "
          "as a .disabled Kiln mod");
    check(g_created == std::vector<std::string>{"emf:herald", "emf:raids"},
          "it gets the plain core owner of the same name (lower case), as on a core without kiln.gate: its log lines say emf:<id>");

    g_created.clear(), g_bound.clear();
    g_gate = false;
    check(kemf::package_owner(&api, host, "big_stacks", false) && g_bound.empty() && g_created == std::vector<std::string>{"emf:big_stacks"},
          "without kiln.gate every package gets the plain owner, as before the Gate");

    std::printf("package_owner_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
