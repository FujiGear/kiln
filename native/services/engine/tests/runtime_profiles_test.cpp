// SPDX-License-Identifier: MIT
// Runtime catalog, exact-build parity, malformed data and bounded failure
// paths. Fixture folders only.
#include "host/profile_image.h"
#include "profile_image.h"
#include "profiles.g.h" // test oracle only: the selector's pre-runtime-JSON data
#include "profiles.h"
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <nlohmann/json.hpp>
#include <string>

using namespace kiln::engine;
namespace fs = std::filesystem;
using json = nlohmann::json;
namespace {
// Field-wise legacy layout oracle (no padding comparisons).
bool same(const EcsLayout& a, const EcsLayout& b);
bool same(const WriteLayout& a, const WriteLayout& b);
bool same(const QueueLayout& a, const QueueLayout& b);
bool same(const SpawnLayout& a, const SpawnLayout& b);
bool same(const ResourceWriteLayout& a, const ResourceWriteLayout& b);
bool same(const ItemMapLayout& a, const ItemMapLayout& b);
bool same(const ResourceLayout& a, const ResourceLayout& b);
bool same(const CallRange& a, const CallRange& b);
bool same(const CallRecipe& a, const CallRecipe& b);
bool same(const CallRecipes& a, const CallRecipes& b);
bool same(const ServiceContract& a, const ServiceContract& b);
bool same(const ServiceLayout& a, const ServiceLayout& b);
bool same(const Layout& a, const Layout& b);
template <class T> bool same(const T& a, const T& b) { return a == b; }
template <class T, std::size_t N> bool same(const std::array<T, N>& a, const std::array<T, N>& b) {
    for (std::size_t i = 0; i < N; ++i)
        if (!same(a[i], b[i]))
            return false;
    return true;
}
bool same(const EcsLayout& a, const EcsLayout& b) {
    return same(a.manager_count, b.manager_count) && same(a.manager_table, b.manager_table) &&
           same(a.manager_occupancy, b.manager_occupancy) && same(a.manager_keys, b.manager_keys) &&
           same(a.entity_id, b.entity_id) && same(a.entity_generation, b.entity_generation) &&
           same(a.entity_layout, b.entity_layout) && same(a.entity_storage, b.entity_storage) &&
           same(a.entity_definition, b.entity_definition) && same(a.entity_row, b.entity_row) &&
           same(a.entity_definition_uuid, b.entity_definition_uuid) &&
           same(a.entity_definition_uuid_validated, b.entity_definition_uuid_validated) &&
           same(a.component_bits, b.component_bits) && same(a.component_offsets, b.component_offsets) &&
           same(a.component_strides, b.component_strides) && same(a.maximum_entities, b.maximum_entities);
}
bool same(const WriteLayout& a, const WriteLayout& b) {
    return same(a.enabled, b.enabled) && same(a.registry_lock, b.registry_lock) &&
           same(a.registry_entries, b.registry_entries) && same(a.registry_count, b.registry_count) &&
           same(a.callback, b.callback) && same(a.capacity, b.capacity) && same(a.stride, b.stride) &&
           same(a.row_handle, b.row_handle) && same(a.row_name, b.row_name) && same(a.row_length, b.row_length) &&
           same(a.inline_name, b.inline_name) && same(a.scene_thread, b.scene_thread) &&
           same(a.name_pointer, b.name_pointer) && same(a.name_length, b.name_length) &&
           same(a.name_capacity, b.name_capacity) && same(a.name_capacity_value, b.name_capacity_value) &&
           same(a.thread_handle, b.thread_handle) && same(a.thread_context, b.thread_context) &&
           same(a.thread_stop, b.thread_stop) && same(a.thread_callback, b.thread_callback) &&
           same(a.scene_context, b.scene_context) && same(a.scene_lock, b.scene_lock) &&
           same(a.scene_state, b.scene_state) && same(a.execution_mode, b.execution_mode) &&
           same(a.maximum_bytes, b.maximum_bytes) && same(a.running_state, b.running_state) &&
           same(a.authority_mode, b.authority_mode) && same(a.name_size, b.name_size) && same(a.tracker, b.tracker) &&
           same(a.tracking_context, b.tracking_context) && same(a.tracking_manager, b.tracking_manager) &&
           same(a.tracking_queue_b, b.tracking_queue_b) &&
           same(a.maximum_tracking_capacity, b.maximum_tracking_capacity) &&
           same(a.tracking_registry_a, b.tracking_registry_a) && same(a.tracking_registry_b, b.tracking_registry_b) &&
           same(a.name, b.name) && same(a.tracker_bytes, b.tracker_bytes);
}
bool same(const QueueLayout& a, const QueueLayout& b) {
    return same(a.present, b.present) && same(a.task_state, b.task_state) && same(a.task_records, b.task_records) &&
           same(a.task_count, b.task_count) && same(a.queue_records, b.queue_records) &&
           same(a.queue_count, b.queue_count) && same(a.task_record_stride, b.task_record_stride) &&
           same(a.entity_id_counter, b.entity_id_counter) &&
           same(a.active_tracking_contexts, b.active_tracking_contexts) && same(a.shared_tracker, b.shared_tracker) &&
           same(a.manager_owner, b.manager_owner) && same(a.execution_mode, b.execution_mode) &&
           same(a.buffer_capacity, b.buffer_capacity) && same(a.authority_mode, b.authority_mode);
}
bool same(const SpawnLayout& a, const SpawnLayout& b) {
    return same(a.present, b.present) && same(a.source_entity_ids, b.source_entity_ids) &&
           same(a.allocation_failure_marker, b.allocation_failure_marker);
}
bool same(const ResourceWriteLayout& a, const ResourceWriteLayout& b) {
    return same(a.enabled, b.enabled) && same(a.service_thread, b.service_thread) &&
           same(a.initialized, b.initialized) && same(a.reader, b.reader) &&
           same(a.payload_pointer, b.payload_pointer) && same(a.payload_size, b.payload_size) &&
           same(a.initialized_value, b.initialized_value) && same(a.callback, b.callback) &&
           same(a.name_size, b.name_size) && same(a.name, b.name);
}
bool same(const ItemMapLayout& a, const ItemMapLayout& b) {
    return same(a.enabled, b.enabled) && same(a.type_hash, b.type_hash) && same(a.part_index, b.part_index) &&
           same(a.root_size, b.root_size) && same(a.item_id_offset, b.item_id_offset) &&
           same(a.guid_offset, b.guid_offset) && same(a.map_offset, b.map_offset) &&
           same(a.header_size, b.header_size) && same(a.bits_offset, b.bits_offset) &&
           same(a.capacity_offset, b.capacity_offset) && same(a.keys_offset, b.keys_offset) &&
           same(a.values_offset, b.values_offset) && same(a.count_offset, b.count_offset) &&
           same(a.maximum_capacity, b.maximum_capacity) && same(a.maximum_probes, b.maximum_probes);
}
bool same(const ResourceLayout& a, const ResourceLayout& b) {
    return same(a.main_active_context_offset, b.main_active_context_offset) &&
           same(a.context_item_registry_offset, b.context_item_registry_offset) &&
           same(a.item_registry_service_offset, b.item_registry_service_offset) &&
           same(a.item_registry_handle_offset, b.item_registry_handle_offset) &&
           same(a.item_registry_resource_pointer_offset, b.item_registry_resource_pointer_offset) &&
           same(a.resource_service_reader_offset, b.resource_service_reader_offset) &&
           same(a.resource_service_chunk_table_offset, b.resource_service_chunk_table_offset) &&
           same(a.resource_service_id_callback_offset, b.resource_service_id_callback_offset) &&
           same(a.resource_service_handle_callback_offset, b.resource_service_handle_callback_offset) &&
           same(a.resource_service_id_callback_rva, b.resource_service_id_callback_rva) &&
           same(a.resource_service_handle_callback_rva, b.resource_service_handle_callback_rva) &&
           same(a.resource_service_chunk_count_offset, b.resource_service_chunk_count_offset) &&
           same(a.reader_metadata_offset, b.reader_metadata_offset) &&
           same(a.metadata_map_offset, b.metadata_map_offset) && same(a.bucket_rel32_offset, b.bucket_rel32_offset) &&
           same(a.bucket_count_offset, b.bucket_count_offset) && same(a.keys_rel32_offset, b.keys_rel32_offset) &&
           same(a.key_count_offset, b.key_count_offset) && same(a.values_rel32_offset, b.values_rel32_offset) &&
           same(a.value_count_offset, b.value_count_offset) && same(a.map_header_size, b.map_header_size) &&
           same(a.bucket_stride, b.bucket_stride) && same(a.key_stride, b.key_stride) &&
           same(a.resource_key_size, b.resource_key_size) && same(a.value_stride, b.value_stride) &&
           same(a.resource_offset_offset, b.resource_offset_offset) &&
           same(a.packed_size_offset, b.packed_size_offset) && same(a.chunk_index_offset, b.chunk_index_offset) &&
           same(a.size_mask, b.size_mask) && same(a.chunk_stride, b.chunk_stride) &&
           same(a.chunk_base_pointer_offset, b.chunk_base_pointer_offset) &&
           same(a.chunk_size_offset, b.chunk_size_offset) && same(a.maximum_entries, b.maximum_entries) &&
           same(a.maximum_chunks, b.maximum_chunks) && same(a.maximum_resource_bytes, b.maximum_resource_bytes) &&
           same(a.item_map, b.item_map);
}
bool same(const CallRange& a, const CallRange& b) { return same(a.rva, b.rva) && same(a.size, b.size); }
bool same(const CallRecipe& a, const CallRecipe& b) {
    return same(a.id, b.id) && same(a.arg_count, b.arg_count) && same(a.result_bits, b.result_bits) &&
           same(a.range_count, b.range_count) && same(a.arg_bytes, b.arg_bytes) && same(a.ranges, b.ranges);
}
bool same(const CallRecipes& a, const CallRecipes& b) { return same(a.recipe, b.recipe); }
bool same(const ServiceContract& a, const ServiceContract& b) {
    return same(a.key, b.key) && same(a.key_size, b.key_size) && same(a.key_hash, b.key_hash) &&
           same(a.type_hash, b.type_hash) && same(a.size, b.size) && same(a.descriptor, b.descriptor) &&
           same(a.function, b.function) && same(a.metadata, b.metadata) && same(a.metadata_slot, b.metadata_slot);
}
bool same(const ServiceLayout& a, const ServiceLayout& b) {
    return same(a.enabled, b.enabled) && same(a.records, b.records) && same(a.record_count, b.record_count) &&
           same(a.stride, b.stride) && same(a.record_hash, b.record_hash) && same(a.normal, b.normal) &&
           same(a.alternate, b.alternate) && same(a.map_bits, b.map_bits) && same(a.map_capacity, b.map_capacity) &&
           same(a.map_keys, b.map_keys) && same(a.map_values, b.map_values) && same(a.map_count, b.map_count) &&
           same(a.maximum_records, b.maximum_records) && same(a.maximum_capacity, b.maximum_capacity) &&
           same(a.systems, b.systems) && same(a.system_count, b.system_count) &&
           same(a.system_stride, b.system_stride) && same(a.normal_bindings, b.normal_bindings) &&
           same(a.alternate_bindings, b.alternate_bindings) && same(a.normal_count, b.normal_count) &&
           same(a.alternate_count, b.alternate_count) && same(a.maximum_systems, b.maximum_systems) &&
           same(a.contract_count, b.contract_count) && same(a.contracts, b.contracts);
}
bool same(const Layout& a, const Layout& b) {
    return same(a.dedicated_server, b.dedicated_server) && same(a.image_size, b.image_size) &&
           same(a.root_rva, b.root_rva) && same(a.root_vtable, b.root_vtable) &&
           same(a.client_vtable, b.client_vtable) && same(a.controller_vtable, b.controller_vtable) &&
           same(a.client_offset, b.client_offset) && same(a.controller_offset, b.controller_offset) &&
           same(a.controller_back_pointer, b.controller_back_pointer) &&
           same(a.main_owner_offset, b.main_owner_offset) && same(a.ecs, b.ecs) &&
           same(a.execution_owner_offset, b.execution_owner_offset) &&
           same(a.registry_owner_offset, b.registry_owner_offset) &&
           same(a.entity_manager_offset, b.entity_manager_offset) &&
           same(a.manager_owner_offset, b.manager_owner_offset) && same(a.authority, b.authority) &&
           same(a.client_scene_offset, b.client_scene_offset) && same(a.scene_entries_offset, b.scene_entries_offset) &&
           same(a.scene_count_offset, b.scene_count_offset) && same(a.scene_capacity_offset, b.scene_capacity_offset) &&
           same(a.entry_stride, b.entry_stride) && same(a.entry_context_offset, b.entry_context_offset) &&
           same(a.entry_uuid_offset, b.entry_uuid_offset) && same(a.entry_state_offset, b.entry_state_offset) &&
           same(a.maximum_scenes, b.maximum_scenes) && same(a.entry_ready_state, b.entry_ready_state) &&
           same(a.entities, b.entities) && same(a.write, b.write) && same(a.queue, b.queue) && same(a.spawn, b.spawn) &&
           same(a.resource_write, b.resource_write) && same(a.resource, b.resource) && same(a.calls, b.calls) &&
           same(a.services, b.services);
}
bool same_layout(const Layout& a, const Layout& b) { return same(a, b); }
int checks = 0, failures = 0;
void check(bool ok, const std::string& what) {
    ++checks;
    if (!ok) {
        ++failures;
        std::fprintf(stderr, "FAIL %s\n", what.c_str());
    }
}
ImageFacts facts(const Profile& p) {
    return {true,
            p.target,
            p.sha256,
            p.timestamp,
            p.size_of_image,
            4,
            std::string(p.target) == "enshrouded.exe" ? KILN_SIDE_CLIENT : KILN_SIDE_SERVER};
}
void write(const fs::path& file, const std::string& data) { std::ofstream(file) << data; }
} // namespace
int main(int argc, char** argv) {
    if (argc != 3 && argc != 4)
        return 2;
    const fs::path source = argv[1], scratch = argv[2];
    fs::create_directories(scratch);
    for (const auto& before : generated::kProfiles) {
        const auto image = facts(before);
        const auto side = image.side == KILN_SIDE_CLIENT ? "client" : "server";
        ProfileCatalog catalog;
        const auto selected = catalog.load(source / side, image);
        check(selected.status == KILN_ENGINE_EXACT && selected.profile,
              std::string(before.id) + " exact JSON selection");
        if (!selected.profile)
            continue;
        const auto& after = *selected.profile;
        check(std::string(after.id) == before.id && after.sections == before.sections &&
                  after.schema_version == before.schema_version && after.archive_format == before.archive_format,
              std::string(before.id) + " identity/sections unchanged");
        // Each typed layout field is checked below, independently of object
        // padding.
        check(same_layout(after.layout, before.layout), std::string(before.id) + " every typed layout field unchanged");
        check(std::string(after.attribute_calculation_model) == before.attribute_calculation_model,
              std::string(before.id) + " attribute model unchanged");
        check(after.leaf_count == before.leaf_count, std::string(before.id) + " leaf count unchanged");
        for (std::size_t i = 0; i < after.leaf_count && i < before.leaf_count; ++i) {
            const auto& a = after.leaves[i];
            const auto& b = before.leaves[i];
            check(std::string(a.key) == b.key && a.kind == b.kind && a.value == b.value && (!a.text == !b.text) &&
                      (!a.text || std::string(a.text) == b.text),
                  std::string(before.id) + " leaf " + b.key);
        }
        const auto fixture = kiln_test_image_directory(before) / before.target;
        auto witnesses = [&](const Profile& p, const fs::path& file) {
            try {
                validate_profile_image(p, file);
                return true;
            } catch (const std::exception& e) {
                std::fprintf(stderr, "witness: %s\n", e.what());
                return false;
            }
        };
        check(witnesses(after, fixture), std::string(before.id) + " PE witnesses pass");
        auto bad = after;
        bad.layout.write.callback++;
        check(!witnesses(bad, fixture), "interior code address held by .pdata witness");
        bad = after;
        bad.layout.write.tracker_bytes[0] ^= 1;
        check(!witnesses(bad, fixture), "wrong change tracker guard held");
        bad = after;
        bad.layout.write.registry_lock = bad.layout.client_vtable;
        check(!witnesses(bad, fixture), "registry outside .data held");
        bad = after;
        bad.timestamp++;
        check(!witnesses(bad, fixture), "wrong on-disk PE identity held");
        if (argc == 4) {
            const std::string id = before.id;
            const auto exe =
                fs::path(argv[3]) / (std::string(side) + "-" + id.substr(id.find_last_of('-') + 1)) / before.target;
            check(witnesses(after, exe), std::string(before.id) + " actual static-copy witnesses pass");
        }
        std::printf("PARITY %s %s -> %s exact; sections=0x%x; all layout fields "
                    "and leaves equal\n",
                    side, before.id, after.id, after.sections);
        auto wrong = image;
        wrong.timestamp++;
        check(catalog.load(source / side, wrong).profile == nullptr, "timestamp mismatch held");
        wrong = image;
        wrong.size_of_image++;
        check(catalog.load(source / side, wrong).profile == nullptr, "size mismatch held");
        wrong = image;
        wrong.sha256[0] = wrong.sha256[0] == '0' ? '1' : '0';
        check(catalog.load(source / side, wrong).profile == nullptr, "sha mismatch held");
        wrong = image;
        wrong.archive_format = 3;
        check(catalog.load(source / side, wrong).profile == nullptr, "KFC3 held");
    }
    const auto image = facts(generated::kProfiles[0]);
    {
        ProfileCatalog catalog;
        const auto result = catalog.load(static_cast<const KilnApi*>(nullptr), image);
        check(!result.profile && result.status == KILN_ENGINE_UNKNOWN_BUILD && std::strstr(result.why, "profile"),
              "API-path refusal keeps the typed unknown-build status and reason");
    }
    json valid;
    for (const auto& entry : fs::directory_iterator(source / "client")) {
        std::ifstream f(entry.path());
        auto p = json::parse(f);
        if (p["image"]["sha256"] == image.sha256)
            valid = std::move(p);
    }
    const auto candidate = scratch / "profile.json";
    auto refuses = [&](const json& p, const char* what) {
        write(candidate, p.dump());
        ProfileCatalog catalog;
        const auto s = catalog.load(scratch, image);
        check(!s.profile && s.status != KILN_ENGINE_EXACT && s.why && *s.why, what);
    };
    auto p = valid;
    p["schemaVersion"] = 3;
    refuses(p, "unsupported schema held");
    p = valid;
    p["schemaVersion"] = true;
    refuses(p, "boolean schema held");
    p = valid;
    p["id"] = "beta_untrusted";
    refuses(p, "beta input held");
    p = valid;
    p["id"] = "";
    refuses(p, "empty id held");
    p = valid;
    p["id"] = std::string("bad\0id", 6);
    refuses(p, "embedded NUL held");
    p = valid;
    p["provenance"]["resourceReadValidated"] = false;
    refuses(p, "unvalidated reads held");
    p = valid;
    p["provenance"]["ecsWriteGateValidated"] = false;
    refuses(p, "unvalidated gate held");
    p = valid;
    p["ownerLayout"]["controllerVtableRva"] = image.size_of_image;
    refuses(p, "RVA outside image held");
    p = valid;
    p["ecsReadLayout"]["maximumEntities"] = 0;
    refuses(p, "zero entity limit held");
    p = valid;
    p["ecsReadLayout"]["sceneEntryStride"] = 8;
    refuses(p, "short scene record held");
    p = valid;
    p["ecsWriteLayout"]["threadNameCapacity"] = 65;
    refuses(p, "oversized thread name held");
    p = valid;
    p["ecsWriteLayout"]["changeTrackerBytes"] = "00";
    refuses(p, "short tracker guard held");
    p = valid;
    p["resourceLayout"]["map"]["headerSize"] = 1;
    refuses(p, "short resource header held");
    p = valid;
    p["resourceLayout"]["itemIdMap"]["maximumProbes"] = 0;
    refuses(p, "invalid item map held");
    p = valid;
    p["entityCommandQueueLayout"]["bufferCapacity"] = 1;
    refuses(p, "short queue held");
    p = valid;
    p["ownerLayout"]["clientPointerOffset"] = -1;
    refuses(p, "negative offset held");
    p = valid;
    p["ownerLayout"]["clientPointerOffset"] = 4.5;
    refuses(p, "fractional offset held");
    p = valid;
    p["image"]["timestamp"] = 0x100000000ull;
    refuses(p, "overflowing timestamp held");
    p = valid;
    p.erase("resourceLayout");
    refuses(p, "missing required layout held");
    p = valid;
    p["engineCalls"] = {{"UnknownRecipe", json::object()}};
    refuses(p, "unknown recipe held");
    ProfileCatalog catalog;
    write(candidate, "{");
    check(!catalog.load(scratch, image).profile, "invalid JSON held");
    write(candidate, "{\"id\":\"duplicate\", " + valid.dump().substr(1));
    check(!catalog.load(scratch, image).profile, "duplicate JSON key held");
    write(candidate, valid.dump());
    write(scratch / "duplicate.json", valid.dump());
    check(catalog.load(scratch, image).status == KILN_ENGINE_AMBIGUOUS, "two exact profiles held, never first wins");
    fs::remove(scratch / "duplicate.json");
    // An invalid profile of another exe (a stale or foreign file) cannot be a
    // second match and does not hold this build; unreadable identity does.
    auto other = valid;
    other["image"]["sha256"] = std::string(64, 'f');
    other.erase("resourceLayout");
    write(scratch / "other.json", other.dump());
    check(catalog.load(scratch, image).status == KILN_ENGINE_EXACT, "invalid profile of another exe does not hold");
    other = valid;
    other.erase("image");
    write(scratch / "other.json", other.dump());
    check(!catalog.load(scratch, image).profile, "profile without a readable identity held");
    write(scratch / "other.json", "{");
    check(!catalog.load(scratch, image).profile, "unparsable neighbour held");
    fs::remove(scratch / "other.json");
    write(candidate, std::string(1024 * 1024 + 1, ' '));
    check(!catalog.load(scratch, image).profile, "oversized file held");
    write(candidate, std::string(80, '[') + "0" + std::string(80, ']'));
    check(!catalog.load(scratch, image).profile, "excessive nesting held");
    fs::remove(candidate);
    auto plain = [&](const Selection& s, const char* what) {
        const std::string why = s.why ? s.why : "";
        check(!s.profile && s.status == KILN_ENGINE_UNKNOWN_BUILD && why.find("kiln/sigdb/engine/client") != std::string::npos &&
                  why.find("repair or reinstall Kiln") != std::string::npos &&
                  why.find(scratch.string()) == std::string::npos,
              what);
    };
    plain(catalog.load(scratch, image, "kiln/sigdb/engine/client"), "empty directory held with a plain reason");
    plain(catalog.load(scratch / "absent", image, "kiln/sigdb/engine/client"),
          "missing directory held with a plain reason, no install path");
    std::printf("runtime profiles: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
