// SPDX-License-Identifier: MIT
// ai.target's layout from the game's reflection (ai_target_layout.h) over a fake kiln.types of server 26430253 (=
// client 26430625) and of server 27054986: the old build's layout is exactly the former compiled-in one, the new build's
// is its own, and every reflection that does not describe what the codec writes is refused with a reason.
#include <cstdio>
#include <string>

#include "../ai_target_layout.h"
#include "ai_target_builds.h"

namespace {
namespace at = kw::aitarget;
int passed = 0, failed = 0;
void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    ok ? ++passed : ++failed;
}
bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

// read_layout over `b`: the layout (unknown when refused) and why
at::Layout read(aibuilds::Build& b, std::string* why, bool* ok = nullptr) {
    at::Layout l;
    const bool r = at::read_layout(aibuilds::serve(b), &l, why);
    if (ok) *ok = r;
    return l;
}

void test_builds() {
    auto old_b = aibuilds::old_build();
    std::string why;
    bool ok = false;
    const at::Layout old_l = read(old_b, &why, &ok);
    check(ok && why.empty() && old_l == aibuilds::kOld,
          "server 26430253 / client 26430625: the reflected layout is the former compiled-in one (0xb20, slot 0x1b0, "
          "queries 0xa20, timer 0xb10, SelectedTargets 0x888)");
    check(old_l.aggro_size == 0xb20 && old_l.target_stride == 0x1b0 && old_l.queries == 0xa20 && old_l.switch_timer == 0xb10 &&
              old_l.allow_switches == 0xb18 && old_l.target_entity == 0x34 && old_l.query_stride == 0x28 &&
              old_l.query_next == 8 && old_l.target_count == 6 && old_l.selected_size == 0x888 && old_l.info_stride == 0x88 &&
              old_l.info_entity == 0x64 && old_l.info_counter == 0x80 && old_l.info_flags == 0x82 && old_l.info_count == 16,
          "server 26430253: every offset as the binder wrote before (byte-identical)");
    auto new_b = aibuilds::new_build();
    why.clear();
    const at::Layout new_l = read(new_b, &why, &ok);
    check(ok && why.empty() && new_l == aibuilds::kNew, "server 27054986: the reflected layout is its own");
    check(new_l.aggro_size == 0xaf0 && new_l.target_stride == 0x1a8 && new_l.queries == 0x9f0 && new_l.switch_timer == 0xae0 &&
              new_l.allow_switches == 0xae8 && new_l.target_entity == 0x34 && new_l.query_next == 8 && new_l.target_count == 6,
          "server 27054986: DynamicAggro 0xaf0, AggroTarget 0x1a8 (entityId still +0x34), path queries +0x9f0, timer +0xae0");
    check(new_l.selected_size == 0x888 && new_l.info_entity == 0x64 && new_l.info_counter == 0x80 && new_l.info_flags == 0x82,
          "server 27054986: SelectedTargets unchanged");
    check(at::describe(new_l).find("DynamicAggro 0xaf0 (6 slots +0x0 x 0x1a8, entityId +0x34; path queries +0x9f0 x 0x28") == 0,
          "describe: the kiln.log line names the build's layout");
}

void test_no_types() {
    at::Layout l = aibuilds::kOld;
    std::string why;
    check(!at::read_layout(nullptr, &l, &why) && l == aibuilds::kOld && has(why, "kiln.types is not loaded"),
          "no kiln.types: refused with the reason, the out layout untouched");
    KilnTypesApi partial{};
    partial.header = {sizeof(KilnTypesApi), KILN_TYPES_VERSION};
    why.clear();
    check(!at::read_layout(&partial, &l, &why) && has(why, "kiln.types is not loaded"),
          "a kiln.types table without type_by_name / type_info / type_field: refused");
}

// One broken reflection: `edit` changes a copy of `base`; the read must refuse with `expect` in its reason.
template <class Edit> void refused(const char* label, Edit edit, const std::string& expect, bool from_new = false) {
    auto b = from_new ? aibuilds::new_build() : aibuilds::old_build();
    edit(b);
    std::string why;
    bool ok = true;
    const at::Layout l = read(b, &why, &ok);
    check(!ok && l == at::Layout{} && has(why, expect), std::string("refused: ") + label + " (" + why + ")");
}

void test_refusals() {
    using B = aibuilds::Build;
    refused("no DynamicAggro", [](B& b) { b.nodes.erase("keen::ecs::DynamicAggro"); }, "keen::ecs::DynamicAggro is not a reflected struct");
    refused("no SelectedTargets", [](B& b) { b.nodes.erase("keen::ecs::SelectedTargets"); }, "keen::ecs::SelectedTargets is not a reflected struct");
    refused("DynamicAggro.targets renamed", [](B& b) { b.field("keen::ecs::DynamicAggro", "targets")->name = "slots"; },
            "DynamicAggro.targets is not reflected");
    refused("AggroTarget.entityId renamed", [](B& b) { b.field("keen::ecs::AggroTarget", "entityId")->name = "id"; },
            "AggroTarget.entityId is not reflected", true);
    refused("AggroTarget.entityId 8 bytes", [](B& b) { b.field("keen::ecs::AggroTarget", "entityId")->type = "keen::sint64"; },
            "AggroTarget.entityId is not a 32-bit entity id");
    refused("pathQueries gone", [](B& b) { b.field("keen::ecs::DynamicAggro", "pathQueries")->name = "queries"; },
            "DynamicAggro.pathQueries is not reflected");
    refused("one path query fewer than slots",
            [](B& b) { b.nodes["keen::StaticArray<keen::ecs::AggroTargetPathQuery,6>"].size = 200; },
            "not one path query per target slot");
    refused("targets not a StaticArray", [](B& b) { b.nodes["keen::StaticArray<keen::ecs::AggroTarget,6>"].kind = KILN_TYPE_DS_ARRAY; },
            "DynamicAggro.targets is not a StaticArray of AggroTarget");
    refused("targets not whole elements", [](B& b) { b.nodes["keen::StaticArray<keen::ecs::AggroTarget,6>"].size = 2590; },
            "DynamicAggro.targets is not a StaticArray of AggroTarget");
    refused("nextCheckTime a float", [](B& b) { b.field("keen::ecs::AggroTargetPathQuery", "nextCheckTime")->type = "keen::float"; },
            "AggroTargetPathQuery.nextCheckTime is not a 64-bit time");
    refused("nextAllowedTargetChangeTime gone",
            [](B& b) { b.field("keen::ecs::DynamicAggro", "nextAllowedTargetChangeTime")->name = "nextChange"; },
            "DynamicAggro.nextAllowedTargetChangeTime is not reflected", true);
    refused("Time no longer one sint64", [](B& b) { b.nodes["keen::Time"].fields[0].type = "keen::float"; b.nodes["keen::Time"].size = 8; },
            "is not a 64-bit time");
    refused("allowTargetSwitches 4 bytes", [](B& b) { b.field("keen::ecs::DynamicAggro", "allowTargetSwitches")->type = "keen::uint32"; },
            "DynamicAggro.allowTargetSwitches is not a one-byte bool");
    refused("allowTargetSwitches a byte enum", [](B& b) {
                b.field("keen::ecs::DynamicAggro", "allowTargetSwitches")->type = "keen::ecs::LockedTargetFlags";
            }, "DynamicAggro.allowTargetSwitches is not a one-byte bool");
    refused("changeCounter a uint32", [](B& b) { b.field("keen::ecs::TargetInfo", "changeCounter")->type = "keen::uint32"; },
            "TargetInfo.changeCounter is not a uint16");
    refused("flags a uint16", [](B& b) { b.field("keen::ecs::TargetInfo", "flags")->type = "keen::uint16"; },
            "TargetInfo.flags is not a one-byte mask");
    refused("targetEntityId gone", [](B& b) { b.field("keen::ecs::TargetInfo", "targetEntityId")->name = "target"; },
            "TargetInfo.targetEntityId is not reflected");
    refused("the timer inside the slots", [](B& b) { b.field("keen::ecs::DynamicAggro", "nextAllowedTargetChangeTime")->offset = 0x10; },
            "overlap");
    refused("the timer past the component", [](B& b) { b.nodes["keen::ecs::DynamicAggro"].size = 0xb12; },
            "nextAllowedTargetChangeTime lies outside the component");
    refused("the counter over the entity id", [](B& b) { b.field("keen::ecs::TargetInfo", "changeCounter")->offset = 0x66; },
            "overlap");
}

void test_typedefs_and_bases() {
    // a typedef in front of a field type, and a field inherited from a base class, still read by name
    auto b = aibuilds::new_build();
    b.add(aibuilds::Node{"keen::ecs::TargetCounter", KILN_TYPE_TYPEDEF, 2, "keen::uint16", {}});
    b.field("keen::ecs::TargetInfo", "changeCounter")->type = "keen::ecs::TargetCounter";
    b.add(aibuilds::Node{"keen::ecs::DynamicAggroBase", KILN_TYPE_STRUCT, 2800, "",
                         {{"allowTargetSwitches", 2792, "keen::bool"}}});
    auto& aggro = b.nodes["keen::ecs::DynamicAggro"];
    aggro.inner = "keen::ecs::DynamicAggroBase";
    aggro.fields.pop_back();  // allowTargetSwitches now the base's
    std::string why;
    bool ok = false;
    const at::Layout l = read(b, &why, &ok);
    check(ok && l == aibuilds::kNew, "typedef'd field types and base-class fields read by name (" + why + ")");
}
}  // namespace

int main() {
    test_builds();
    test_no_types();
    test_refusals();
    test_typedefs_and_bases();
    std::printf("ai_target_layout_test: %d passed, %d failed\n", passed, failed);
    return failed ? 1 : 0;
}
