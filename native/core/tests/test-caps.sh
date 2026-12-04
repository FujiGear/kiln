#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Host tests of the capability registry (services/caps.cpp, kiln.caps) and of sigdb::feature_problem, with ASan/UBSan:
#   native/core/tests/test-caps.sh
# Build output: $KILN_OUT/core-tests (KILN_OUT default native/build).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
out=${KILN_OUT:-$here/../../build}/core-tests
mkdir -p "$out"
cxx=${CXX:-$(command -v clang++ || command -v g++)}
flags=(-std=c++20 -O1 -g -Wall -Wextra -pthread -fsanitize=address,undefined -fno-sanitize-recover=undefined
       -I"$here/stubs" -I"$here/../abi" -I"$here/../../third_party")
# sigdb checks `sig` descriptors against the function's code (services/hooks_fingerprint.cpp, decoded with Zydis)
cc=${CC:-$(command -v clang || command -v gcc)}
zy=$here/../../third_party/safetyhook
[[ $out/zydis-host.o -nt $zy/Zydis.c ]] || "$cc" -O1 -w -DZYDIS_STATIC_BUILD -DZYCORE_STATIC_BUILD -I"$zy" -c -o "$out/zydis-host.o" "$zy/Zydis.c"
flags+=(-DZYDIS_STATIC_BUILD -DZYCORE_STATIC_BUILD -I"$here/../src" -I"$zy")
fp=("$here/../src/services/hooks_fingerprint.cpp" "$out/zydis-host.o")
"$cxx" "${flags[@]}" -o "$out/sigdb_problem_test" "$here/sigdb_problem_test.cpp" "${fp[@]}"
"$out/sigdb_problem_test" "$out"
# the client gate's list, as the core's build generates it (a bad native/core/gates/*.json fails here too)
python3 -I "$here/../gates/gen.py" "$here/../gates" "$out/kiln_gates.g.h"
"$cxx" "${flags[@]}" -I"$out" -o "$out/caps_test" "$here/caps_test.cpp" "${fp[@]}"
# a subscriber that deadlocks the registry hangs the test: the time limit turns that into a failure (it is above the
# test's own 300 s bound on a wait that must end, so a slow wait still names its check)
# the repository's sigdb/: its build records answer the seven moved exact-build lists as the lists did
timeout 600 "$out/caps_test" "$out" "$here/../../../sigdb"
# The build record's holds reach the boot (boot.cpp has no host test of its own; caps_test's record_holds runs the same
# steps): read once after the build's verified answer and handed to the gate before native mods, early plugins and the
# resolve (capability holds); after the resolve sigdb applies the feature holds, before the report, the rows and every
# service, under both policies; the "unavailable on this build" lines leave out a held feature (named once already).
python3 -I - "$here/../src/boot.cpp" <<'PY'
import re, sys
code = open(sys.argv[1]).read()
def need(ok, what):
    if not ok:
        sys.exit("FAIL boot.cpp: " + what)
    print("PASS boot.cpp: " + what)
body = code[code.find("\nvoid boot() {"):]
at = lambda s: body.find(s)
v, b = at("build_verified(side, image().sha256, &note)"), at("const std::vector<BuildHold> holds = build_holds(side, image().sha256);")
g1, g2 = at("gate_holds(holds, {});"), at("gate_holds(holds, sigdb::set_holds(holds));")
need(0 <= v < b < g1 and body.count("build_holds(") == 1 and body.count("gate_holds(") == 2,
     "the record's holds are read once, right after its verified answer, and handed to the gate")
need(g1 < at("native_mods::discover(verified)") and g1 < at("native_mods::run_early()") and g1 < at("early_plugins::run()"),
     "capability holds are in the gate before any native mod or early plugin runs")
r, w = at("sigdb::load_and_resolve(definitions"), at("sigdb::write_report(")
need(0 <= r < g2 < w and g2 < at("caps::core_rows(hooks, verified, f.safe_idle)") and g2 < at("svc::init_all()"),
     "feature holds go to sigdb after the resolve, before the report, the rows and the services")
need(re.search(r"if \(resolved\) \{\s*gate_holds\(holds, sigdb::set_holds\(holds\)\);", body) is not None,
     "whenever definitions resolved (both policies, verified or not)")
need(re.search(r"for \(const auto& feature : sigdb::failed_features\(\)\)\s*if \(!sigdb::held\(feature, nullptr\)\)", body)
     is not None, "the 'unavailable on this build' lines leave out held features (named once by the gate)")
need(re.search(r"gates::set_build_holds\(rows\);\s*caps::holds_changed\(\);", code) is not None,
     "gate_holds hands the set to the gate and has kiln.caps rebuild the gate rows")
# Since 0.2.0-dev.32.15 (pr-q3): entry detours land where a function starts. The hooks engine asks boot's entry_check
# from right after the resolve and its holds, before the tick hook, the services and every mod's hook; a refused symbol's
# features are held for the session and their rows (core and fragment) follow (caps_test session_holds runs those steps).
# Only the refused link's own definitions are held: Kiln's (the core, owner 0, and Kiln's services) or, for any other
# owner, the fragments that owner loaded; a mod's link never holds Kiln's features.
e = at("hooks::chain::set_entry_check(&entry_check);")
need(0 <= g2 < e < at("tick::install()") and e < at("svc::init_all()") and body.count("set_entry_check(") == 1,
     "the entry check is wired once, after the resolve and its holds, before the tick hook and the services")
fn = code[code.find("static bool entry_check(KilnOwner owner, uintptr_t target, std::string* why) {"):]
fn = fn[:fn.find("\n}\n")]
steps = [fn.find(s) for s in ("sigdb::function_start(target", "sigdb::symbol_name_at(target)",
                              "const bool kiln = owner == 0 || service_owner(owner);", "sigdb::hold_at(target, *why, kiln, owner)")]
need(fn and all(x >= 0 for x in steps) and steps == sorted(steps) and
     "caps::features_changed(held.features)" in fn and "caps::fragment_rows(id)" in fn and fn.count("return false;") == 1,
     "entry_check refuses only a sigdb symbol that is no function start and holds the features of the link's owner's "
     "definitions (Kiln's for the core and its services, else the owner's fragments), with their rows following")
# Since 0.2.0-dev.32.15 (pr-s4): mid-link site contracts. The hooks engine asks boot's site_check with the entry check;
# the owner's own definitions decide (Kiln's: the core's contracts; a mod's: its fragments'), and a refusal holds the
# owner's features there with their rows following.
sc = at("hooks::chain::set_site_check(&site_check);")
need(0 <= e < sc < at("tick::install()") and sc < at("svc::init_all()") and body.count("set_site_check(") == 1,
     "the site check is wired once, with the entry check, before the tick hook and the services")
fn = code[code.find("static bool site_check(KilnOwner owner, uintptr_t target, std::string* why) {"):]
fn = fn[:fn.find("\n}\n")]
steps = [fn.find(s) for s in ("const bool kiln = owner == 0 || service_owner(owner);",
                              "sigdb::site_check(target, why, kiln, owner)", "sigdb::hold_at(target, *why, kiln, owner)")]
need(fn and all(x >= 0 for x in steps) and steps == sorted(steps) and
     "caps::features_changed(held.features)" in fn and "caps::fragment_rows(id)" in fn and fn.count("return false;") == 1,
     "site_check refuses a mid link only on the owner's own failed contract and holds the owner's features there, with "
     "their rows following")
# The record's "qualified" (since 0.2.0-dev.32.15): read once, beside the holds, and handed to sigdb with the feature holds
# (after the resolve, before the report and every service), under both policies
q = at("const std::vector<BuildQualification> qualifications = build_qualifications(side, image().sha256);")
s = at("sigdb::set_qualifications(qualifications);")
need(0 <= b < q < r and body.count("build_qualifications(") == 1 and body.count("set_qualifications(") == 1,
     "the record's qualifications are read once, right after its holds")
need(g2 < s < w and s < at("svc::init_all()") and
     re.search(r"if \(resolved\) \{\s*gate_holds\(holds, sigdb::set_holds\(holds\)\);[^\n]*\s*sigdb::set_qualifications\(qualifications\);", body)
     is not None, "and handed to sigdb whenever definitions resolved, before the report and the services")
PY
# Since 0.2.0-dev.32.17: one boot identity in both files. boot() makes the id and the millisecond start first thing and
# hands them to kiln.caps before anything can write capabilities.json or boot.json; boot.json writes the same two.
python3 -I - "$here/../src/boot.cpp" <<'PY'
import re, sys
code = open(sys.argv[1]).read()
def need(ok, what):
    if not ok:
        sys.exit("FAIL boot.cpp: " + what)
    print("PASS boot.cpp: " + what)
body = code[code.find("\nvoid boot() {"):]
at = lambda s: body.find(s)
sb = at("caps::set_boot(f.boot_id, f.boot_started);")
need(0 <= at("f.boot_id = new_boot_id();") < sb and at("f.boot_started = started_utc;") < sb and body.count("caps::set_boot(") == 1,
     "boot() makes the id and the millisecond start (progress.json's) and hands both to kiln.caps once")
firsts = [at(s) for s in ("write_boot_json(", "caps::core_rows(", "caps::boot_complete(", "init_image()")]
need(all(x < 0 or sb < x for x in firsts), "before the image is read, and before any write of boot.json or capabilities.json")
w = code[code.find("void write_boot_json(const BootFacts& f) {"):]
need('if (!f.boot_id.empty()) doc["bootId"] = f.boot_id;' in w and '{"bootStarted", f.boot_started},' in w,
     "boot.json writes the same bootId and bootStarted, omitting the id if entropy failed")
PY
# Since 0.2.0-dev.32.17: a service DLL's kiln_service_manifest() lists every table its register_service calls publish (the
# rows the core turns wrong-side on a side the DLL does not serve), nothing else, and names its sides.
python3 -I - "$here/../../services" <<'PY'
import glob, os, re, sys
fails, seen = [], 0
for d in sorted(glob.glob(os.path.join(sys.argv[1], "*"))):
    src = {f: open(f, encoding="utf-8", errors="replace").read() for f in glob.glob(os.path.join(d, "*.cpp"))}
    man = [(f, t) for f, t in src.items() if "kiln_service_manifest(void)" in t]
    if not man:
        continue
    seen += 1
    f, t = man[0]
    body = t[t.find("kiln_service_manifest(void)"):]
    body = body[:body.find("\n}\n")]
    listed = set(re.findall(r"\b(KILN_[A-Z0-9_]+_SERVICE)\b", body))
    published = set()
    for text in src.values():
        published |= set(re.findall(r"register_service\([^;]*?\b(KILN_[A-Z0-9_]+_SERVICE)\b", text, re.S))
    name = os.path.basename(d)
    if len(man) != 1: fails.append(f"{name}: {len(man)} manifests")
    if listed != published: fails.append(f"{name}: manifest {sorted(listed)} vs register_service {sorted(published)}")
    if not re.search(r'\\"sides\\":\[\\"(client|server)\\"(,\\"(client|server)\\")?\]', body): fails.append(f"{name}: no sides")
    print(f"PASS manifest: {name} lists {len(listed)} table(s)" if not fails else f"... {name}")
if fails or not seen:
    sys.exit("FAIL service manifests: " + ("; ".join(fails) or "none found"))
print(f"PASS service manifests: {seen} DLL(s), each in step with its register_service calls")
PY
# KilnApi.feature("qualified/<name>/<value>"): a capability the gate holds under <name> answers false for each value too
python3 -I - "$here/../src/api.cpp" <<'PY'
import re, sys
code = open(sys.argv[1]).read()
body = code[code.find("bool KILN_CALL api_feature(KilnStr name) {"):]
body = body[:body.find("\n}\n")]
if re.search(r"!gates::is_held\(f\)\s*&&\s*!gates::is_held\(q\)", body) is None or "f.substr(0, f.find('/'))" not in body:
    sys.exit("FAIL api.cpp: qualified/<name>/<value> is not judged by the gate under <name>")
print("PASS api.cpp: qualified/<name>/<value> is judged by the gate under <name>")
PY
