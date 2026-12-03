// SPDX-License-Identifier: MIT
// gate: exempt kiln record (bounded JSON and read-only executable files, no process game-memory access)
// Runtime schema/layout validation, adapted from ShroudForge (MIT, Copyright
// (c) 2026 bonsaibauer), configure_engine_layout.cpp and
// parse_resource_layout.cpp; Kiln extensions mirror tools/engine/generate.py.
// No V1 compiled-in queue/spawn defaults: write profiles must carry explicit V2
// data.
#include "profiles.h"
#include "profile_image.h"
#include <algorithm>
#include <fstream>
#include <limits>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string_view>

namespace kiln::engine {
namespace {
using json = nlohmann::json;
std::size_t offset(const json& object, const char* key, std::size_t maximum = 0x4000000) {
    const auto& value = object.at(key);
    if (!value.is_number_unsigned() || value.get<std::uint64_t>() > maximum)
        throw std::runtime_error(std::string("profile integer out of range: ") + key);
    return value.get<std::size_t>();
}
bool hex64(std::string_view s) {
    return s.size() == 64 &&
           std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}
Layout parse_engine(const json& profile, std::size_t image_size, std::uint32_t& sections) {
    const auto& version_value = profile.at("schemaVersion");
    if (!version_value.is_number_integer() || (version_value != 1 && version_value != 2))
        throw std::runtime_error("unsupported engine owner profile format");
    const auto version = version_value.get<unsigned>();
    if (version == 1 && (profile.contains("entityCommandQueueLayout") || profile.contains("buildingPropSpawnLayout")))
        throw std::runtime_error("explicit queue and spawn layouts require profile format version 2");
    const auto& owners = profile.at("ownerLayout");
    Layout layout{};
    layout.image_size = image_size;
    layout.dedicated_server = profile.at("target") == "enshrouded_server.exe";
    layout.root_rva = offset(owners, "rootObjectRva", image_size - 1);
    layout.root_vtable = offset(owners, "rootVtableRva", image_size - 1);
    layout.client_offset = offset(owners, "clientPointerOffset");
    layout.client_vtable = offset(owners, "clientVtableRva", image_size - 1);
    layout.controller_offset = offset(owners, "controllerPointerOffset");
    layout.controller_vtable = offset(owners, "controllerVtableRva", image_size - 1);
    layout.controller_back_pointer = offset(owners, "controllerClientBackPointerOffset");
    layout.main_owner_offset = offset(owners, "controllerMainOwnerOffset");
    if (profile.contains("systemDependencyLayout")) {
        if (!profile.at("provenance").value("systemDependenciesValidated", false))
            throw std::runtime_error("system dependencies lack original scheduler validation");
        const auto& model = profile.at("systemDependencyLayout");
        const auto& slots = model.at("slots");
        const auto source = model.at("source").get<std::string>();
        if (model.at("id") != "ecs-system-dependencies-v1" || source.empty() || !slots.is_array() || slots.size() != 6)
            throw std::runtime_error("invalid system dependency model");
        std::uint32_t offsets{};
        for (const auto& slot : slots) {
            const auto position = offset(slot, "offset", UINT32_MAX);
            const auto role = slot.at("storageRole").get<std::string>();
            const auto access = slot.at("accessMode").get<std::string>();
            if (position < 24 || position > 104 || (position - 24) % 16 || (offsets & (1u << ((position - 24) / 16))) ||
                (role != "runtime" && role != "template") ||
                (role == "template" ? access != "configuration-read" : (access != "read" && access != "write")))
                throw std::runtime_error("invalid or duplicate system dependency slot");
            offsets |= 1u << ((position - 24) / 16);
            offset(slot, "systemRecordMaskOffset", 0x10000);
        }
        offset(model, "recordBuilderRva", image_size - 1);
        offset(model, "accessSetPackRva", image_size - 1);
        offset(model, "compatibilityPredicateRva", image_size - 1);
    }
    if (profile.contains("ecsReadLayout")) {
        if (!profile.at("provenance").value("ecsReadValidated", false))
            throw std::runtime_error("ECS owner layout lacks read validation");
        const auto& ecs = profile.at("ecsReadLayout");
        layout.execution_owner_offset = offset(ecs, "mainExecutionOwnerOffset");
        layout.registry_owner_offset = offset(ecs, "executionRegistryOwnerOffset");
        layout.entity_manager_offset = offset(ecs, "executionEntityManagerOffset");
        layout.manager_owner_offset = offset(ecs, "entityManagerOwnerOffset");
        auto& e = layout.entities;
        e.manager_count = offset(ecs, "entityManagerCount");
        e.manager_table = offset(ecs, "entityManagerTable");
        if (ecs.contains("entityManagerOccupancy") != ecs.contains("entityManagerKeys"))
            throw std::runtime_error("ECS entity hash membership needs both occupancy and keys offsets");
        if (ecs.contains("entityManagerOccupancy")) {
            e.manager_occupancy = offset(ecs, "entityManagerOccupancy");
            e.manager_keys = offset(ecs, "entityManagerKeys");
            if (!e.manager_occupancy || !e.manager_keys)
                throw std::runtime_error("ECS entity hash membership offsets are zero");
        }
        e.entity_id = offset(ecs, "entityId");
        e.entity_generation = offset(ecs, "entityGeneration");
        e.entity_layout = offset(ecs, "entityLayout");
        e.entity_storage = offset(ecs, "entityStorage");
        e.entity_definition = offset(ecs, "entityDefinitionPointer");
        e.entity_row = offset(ecs, "entityRow");
        e.entity_definition_uuid_validated = ecs.contains("entityDefinitionUuidOffset");
        if (e.entity_definition_uuid_validated)
            e.entity_definition_uuid = offset(ecs, "entityDefinitionUuidOffset", 65536);
        e.component_bits = offset(ecs, "componentBits");
        e.component_offsets = offset(ecs, "componentOffsets");
        e.component_strides = offset(ecs, "componentStrides");
        e.maximum_entities = offset(ecs, "maximumEntities", 1u << 20);
        if (!e.maximum_entities)
            throw std::runtime_error("engine entity limit is zero");
        if (ecs.contains("clientSceneOwnerOffset")) {
            if (!profile.at("provenance").value("ecsAuthorityReadValidated", false))
                throw std::runtime_error("local authority owner layout lacks read validation");
            layout.client_scene_offset = offset(ecs, "clientSceneOwnerOffset");
            layout.scene_entries_offset = offset(ecs, "sceneEntriesPointerOffset");
            layout.scene_count_offset = offset(ecs, "sceneEntriesCountOffset");
            layout.scene_capacity_offset = offset(ecs, "sceneEntriesCapacityOffset");
            layout.entry_stride = offset(ecs, "sceneEntryStride", 0x10000);
            layout.entry_context_offset = offset(ecs, "sceneEntryContextOffset");
            layout.entry_uuid_offset = offset(ecs, "sceneEntryUuidOffset");
            layout.entry_state_offset = offset(ecs, "sceneEntryStateOffset");
            layout.entry_ready_state = static_cast<std::uint8_t>(offset(ecs, "sceneEntryReadyState", 255));
            layout.maximum_scenes = offset(ecs, "maximumSceneEntries", 4096);
            if (!layout.maximum_scenes || layout.entry_stride < 24 ||
                layout.entry_context_offset > layout.entry_stride - 8 ||
                layout.entry_uuid_offset > layout.entry_stride - 16 || layout.entry_state_offset >= layout.entry_stride)
                throw std::runtime_error("invalid active scene entry layout");
            layout.authority = true;
        }
        layout.ecs = true;
    }
    if (profile.contains("ecsWriteLayout")) {
        const auto& model = profile.at("ecsWriteLayout");
        const auto& provenance = profile.at("provenance");
        if (!layout.authority || model.at("id") != "ecs-native-thread-scene-gate-v1" ||
            !provenance.value("ecsWriteGateValidated", false))
            throw std::runtime_error("ECS write gate lacks original authority/lifetime validation");
        auto& w = layout.write;
        w.enabled = model.value("enabled", false);
        if (w.enabled && !provenance.value("ecsChangeTrackingValidated", false))
            throw std::runtime_error("ECS writes lack change tracking validation");
        if (w.enabled && !model.value("phaseValidated", false))
            throw std::runtime_error("ECS writes lack original command/epoch phase validation");
        if (model.value("phasePolicy", std::string{}) != "untracked-components")
            throw std::runtime_error("ECS write phase policy must be untracked-components");
        w.registry_lock = offset(model, "threadRegistryLockRva", image_size - sizeof(std::int32_t));
        w.registry_entries = offset(model, "threadRegistryEntriesRva", image_size - 1);
        w.registry_count = offset(model, "threadRegistryCountRva", image_size - sizeof(std::uint16_t));
        w.callback = offset(model, "threadCallbackRva", image_size - 1);
        w.capacity = offset(model, "threadRegistryCapacity", 256);
        w.stride = offset(model, "threadRegistryEntryStride", 256);
        w.row_handle = offset(model, "registryEntryHandleOffset", 256);
        w.row_name = offset(model, "registryEntryNamePointerOffset", 256);
        w.row_length = offset(model, "registryEntryNameLengthOffset", 256);
        w.inline_name = offset(model, "threadInlineNameOffset", 65536);
        w.scene_thread = offset(model, "sceneThreadOffset", 65536);
        w.name_pointer = offset(model, "threadNamePointerOffset", 65536);
        w.name_length = offset(model, "threadNameLengthOffset", 65536);
        w.name_capacity = offset(model, "threadNameCapacityOffset", 65536);
        w.name_capacity_value = offset(model, "threadNameCapacity", w.name.size());
        w.thread_handle = offset(model, "threadHandleOffset", 65536);
        w.thread_context = offset(model, "threadContextOffset", 65536);
        w.thread_stop = offset(model, "threadStopOffset", 65536);
        w.thread_callback = offset(model, "threadCallbackOffset", 65536);
        w.scene_context = offset(model, "sceneContextOffset", 65536);
        w.scene_lock = offset(model, "sceneLockOffset", 65536);
        w.scene_state = offset(model, "sceneStateOffset", 65536);
        w.running_state = static_cast<std::uint8_t>(offset(model, "sceneRunningState", 255));
        w.execution_mode = offset(model, "executionModeOffset");
        w.authority_mode = static_cast<std::uint8_t>(offset(model, "executionAuthorityMode", 255));
        w.maximum_bytes = offset(model, "maximumWriteBytes", 65536);
        w.tracker = offset(model, "changeTrackerRva", image_size - w.tracker_bytes.size());
        w.tracking_context = offset(model, "changeTrackerContextOffset");
        w.tracking_manager = offset(model, "changeTrackerManagerOffset", 65536);
        w.tracking_queue_b = offset(model, "changeTrackerQueueBOffset", 65536);
        w.tracking_registry_a = offset(model, "changeTrackerRegistryAOffset", 65536);
        w.tracking_registry_b = offset(model, "changeTrackerRegistryBOffset", 65536);
        w.maximum_tracking_capacity = offset(model, "maximumTrackingQueueCapacity", 1u << 20);
        const auto tracker_bytes = model.at("changeTrackerBytes").get<std::string>();
        if (tracker_bytes.size() != w.tracker_bytes.size() * 2 || !w.tracker || !w.maximum_tracking_capacity ||
            !w.tracking_registry_a || !w.tracking_registry_b || w.tracking_registry_a == w.tracking_registry_b)
            throw std::runtime_error("invalid original ECS change tracker");
        auto nibble = [](char character) -> unsigned {
            if (character >= '0' && character <= '9')
                return character - '0';
            if (character >= 'a' && character <= 'f')
                return character - 'a' + 10;
            throw std::runtime_error("invalid change tracker guard bytes");
        };
        for (std::size_t index = 0; index < w.tracker_bytes.size(); ++index)
            w.tracker_bytes[index] = static_cast<std::uint8_t>((nibble(tracker_bytes[index * 2]) << 4) |
                                                               nibble(tracker_bytes[index * 2 + 1]));
        const auto name = model.at("threadName").get<std::string>();
        if (!w.capacity || w.stride < 24 || !w.maximum_bytes || !w.registry_lock ||
            w.registry_lock % alignof(std::int32_t) || w.capacity * w.stride > image_size ||
            w.registry_entries > image_size - w.capacity * w.stride || w.row_handle > w.stride - 8 ||
            w.row_name > w.stride - 8 || w.row_length > w.stride - 8 || name.empty() ||
            name.size() > w.name_capacity_value || name.find('\0') != std::string::npos ||
            w.name_capacity_value > w.name.size() || !w.inline_name)
            throw std::runtime_error("invalid native-thread ECS write gate layout");
        std::copy(name.begin(), name.end(), w.name.begin());
        w.name_size = name.size();
    }
    if (version == 2 && layout.authority && layout.write.enabled &&
        (!profile.contains("entityCommandQueueLayout") || !profile.contains("buildingPropSpawnLayout")))
        throw std::runtime_error("version 2 profile requires explicit queue and spawn layouts");
    if (version == 1 && layout.authority && layout.write.enabled)
        throw std::runtime_error("schema 1 write profiles need explicit version 2 queue/spawn data");
    if (version == 2 && profile.contains("entityCommandQueueLayout")) {
        const auto& model = profile.at("entityCommandQueueLayout");
        if (!layout.ecs || !layout.authority || !layout.write.enabled || !model.is_object() || model.size() != 10 ||
            model.at("id") != "ecs-entity-command-queue-v1")
            throw std::runtime_error("invalid original entity command queue layout");
        const auto number = [&](const char* key, std::uint64_t maximum = 0x4000000) {
            const auto& value = model.at(key);
            if (!value.is_number_integer() || (!value.is_number_unsigned() && value.get<std::int64_t>() < 0) ||
                !value.get<std::uint64_t>() || value.get<std::uint64_t>() > maximum)
                throw std::runtime_error(std::string("invalid entity command queue value: ") + key);
            return value.get<std::size_t>();
        };
        QueueLayout queue{};
        queue.present = true;
        queue.task_state = number("taskStateOffset");
        queue.task_records = number("taskRecordsOffset");
        queue.task_count = number("taskCountOffset");
        queue.queue_records = number("queueRecordsOffset");
        queue.queue_count = number("queueCountOffset");
        queue.task_record_stride = number("taskRecordStride", 0x10000);
        queue.entity_id_counter = number("entityIdCounterOffset");
        queue.active_tracking_contexts = number("activeTrackingContextsOffset");
        queue.buffer_capacity = number("bufferCapacity", std::numeric_limits<std::uint32_t>::max());
        // Cover the largest command snapshot used by the admitted adapters.
        if (queue.task_record_stride < 3 * sizeof(std::uintptr_t) || queue.buffer_capacity < 160)
            throw std::runtime_error("invalid original entity command queue extent");
        queue.shared_tracker = layout.write.tracking_context;
        queue.manager_owner = layout.manager_owner_offset;
        queue.execution_mode = layout.write.execution_mode;
        queue.authority_mode = layout.write.authority_mode;
        layout.queue = queue;
    }
    if (version == 2 && profile.contains("buildingPropSpawnLayout")) {
        const auto& model = profile.at("buildingPropSpawnLayout");
        if (!layout.queue.present || !model.is_object() || model.size() != 3 ||
            model.at("id") != "building-prop-spawn-v1")
            throw std::runtime_error("invalid original building prop spawn layout");
        const auto number = [&](const char* key, std::uint64_t minimum, std::uint64_t maximum) {
            const auto& value = model.at(key);
            if (!value.is_number_integer() || (!value.is_number_unsigned() && value.get<std::int64_t>() < 0) ||
                value.get<std::uint64_t>() < minimum || value.get<std::uint64_t>() > maximum)
                throw std::runtime_error(std::string("invalid building prop spawn value: ") + key);
            return value.get<std::uint64_t>();
        };
        SpawnLayout spawn{};
        spawn.present = true;
        spawn.source_entity_ids = static_cast<std::size_t>(number("sourceEntityIdsOffset", 1, 0x4000000));
        spawn.allocation_failure_marker = static_cast<std::uint32_t>(
            number("allocationFailureMarkerValue", 0, std::numeric_limits<std::uint32_t>::max()));
        layout.spawn = spawn;
    }
    if (profile.contains("resourceWriteLayout")) {
        const auto& model = profile.at("resourceWriteLayout");
        auto& r = layout.resource_write;
        if (model.at("id") != "resource-atomic-scalar-v1" || !profile.contains("ecsWriteLayout") ||
            !profile.at("provenance").value("resourceAtomicScalarWriteValidated", false))
            throw std::runtime_error("resource scalar writes lack original worker lifetime validation");
        r.enabled = model.value("enabled", false);
        r.service_thread = offset(model, "serviceThreadOffset", 65536);
        r.callback = offset(model, "threadCallbackRva", image_size - 1);
        r.initialized = offset(model, "serviceInitializedOffset", 65536);
        r.initialized_value = static_cast<std::uint32_t>(offset(model, "serviceInitializedValue", UINT32_MAX));
        r.reader = offset(profile.at("resourceLayout"), "resourceServiceReaderOffset", 65536);
        r.payload_pointer = offset(model, "servicePayloadPointerOffset", 65536);
        r.payload_size = offset(model, "servicePayloadSizeOffset", 65536);
        const auto name = model.at("threadName").get<std::string>();
        if (!r.service_thread || !r.callback || r.initialized_value != 1 || name.empty() ||
            name.size() > layout.write.name_capacity_value || name.find('\0') != std::string::npos)
            throw std::runtime_error("invalid resource content worker layout");
        std::copy(name.begin(), name.end(), r.name.begin());
        r.name_size = name.size();
    }
    if (layout.dedicated_server && (!layout.ecs || !layout.authority || !profile.contains("ecsWriteLayout") ||
                                    layout.root_rva || layout.root_vtable || layout.client_offset))
        throw std::runtime_error("dedicated server requires a validated registered Scene owner layout");
    auto services = profile.value("serviceLayout", nlohmann::json{});
    if (!services.is_null() &&
        (!layout.write.enabled || !profile.at("provenance").value("servicePlainDataValidated", false)))
        throw std::runtime_error("named service data lacks original mutable/lifetime validation");
    sections = KILN_ENGINE_SECTION_OWNERS;
    if (layout.ecs)
        sections |= KILN_ENGINE_SECTION_ECS_READ;
    if (layout.authority)
        sections |= KILN_ENGINE_SECTION_ECS_AUTHORITY;
    if (layout.write.enabled)
        sections |= KILN_ENGINE_SECTION_ECS_WRITE;
    if (layout.resource_write.enabled)
        sections |= KILN_ENGINE_SECTION_RESOURCE_WRITE;
    if (layout.queue.present)
        sections |= KILN_ENGINE_SECTION_COMMAND_QUEUE;
    if (layout.spawn.present)
        sections |= KILN_ENGINE_SECTION_PROP_SPAWN;
    if (profile.contains("systemDependencyLayout"))
        sections |= KILN_ENGINE_SECTION_SYSTEM_DEPENDENCIES;
    if (!services.is_null())
        sections |= KILN_ENGINE_SECTION_SERVICES;
    return layout;
}

ResourceLayout parse_resource(const json& candidate, std::size_t image_size) {
    const auto& value = candidate.at("resourceLayout");
    ResourceLayout result{};
    result.main_active_context_offset = offset(value, "mainActiveContextOffset", 0x1000000);
    result.context_item_registry_offset = offset(value, "contextItemRegistryOffset", 0x1000000);
    result.item_registry_service_offset = offset(value, "itemRegistryServiceOffset", 0x1000000);
    result.item_registry_handle_offset = offset(value, "itemRegistryHandleOffset", 0x1000000);
    result.item_registry_resource_pointer_offset = offset(value, "itemRegistryResourcePointerOffset", 0x1000000);
    result.resource_service_reader_offset = offset(value, "resourceServiceReaderOffset", 0x1000000);
    result.resource_service_id_callback_offset = offset(value, "resourceServiceIdCallbackOffset", 0x1000000);
    result.resource_service_id_callback_rva = offset(value, "resourceServiceIdCallbackRva", image_size);
    result.resource_service_handle_callback_offset = offset(value, "resourceServiceHandleCallbackOffset", 0x1000000);
    result.resource_service_handle_callback_rva = offset(value, "resourceServiceHandleCallbackRva", image_size);
    result.resource_service_chunk_table_offset = offset(value, "resourceServiceChunkTableOffset", 0x1000000);
    result.resource_service_chunk_count_offset = offset(value, "resourceServiceChunkCountOffset", 0x1000000);
    result.reader_metadata_offset = offset(value, "readerMetadataOffset", 0x1000000);
    result.metadata_map_offset = offset(value, "metadataMapOffset", 0x1000000);

    const auto& map = value.at("map");
    result.bucket_rel32_offset = offset(map, "bucketRel32Offset", 0x1000);
    result.bucket_count_offset = offset(map, "bucketCountOffset", 0x1000);
    result.keys_rel32_offset = offset(map, "keysRel32Offset", 0x1000);
    result.key_count_offset = offset(map, "keyCountOffset", 0x1000);
    result.values_rel32_offset = offset(map, "valuesRel32Offset", 0x1000);
    result.value_count_offset = offset(map, "valueCountOffset", 0x1000);
    result.map_header_size = offset(map, "headerSize", 0x1000);
    result.bucket_stride = offset(map, "bucketStride", 64);
    result.key_stride = offset(map, "keyStride", 64);
    result.resource_key_size = offset(map, "resourceKeySize", 64);
    result.value_stride = offset(map, "valueStride", 64);
    if (result.bucket_stride != 8 || result.key_stride != 32 || result.resource_key_size != 24 ||
        result.value_stride != 8)
        throw std::runtime_error("unsupported ResourceService map record layout");

    const auto& entry = value.at("valueEntry");
    result.resource_offset_offset = offset(entry, "resourceOffsetOffset", 7);
    result.packed_size_offset = offset(entry, "packedSizeOffset", 7);
    result.chunk_index_offset = offset(entry, "chunkIndexOffset", 7);
    result.size_mask = offset(entry, "sizeMask", 0xffffff);
    if (result.resource_offset_offset + sizeof(std::uint32_t) > result.value_stride ||
        result.packed_size_offset + sizeof(std::uint32_t) > result.value_stride ||
        result.chunk_index_offset >= result.value_stride || result.size_mask != 0xffffff)
        throw std::runtime_error("invalid ResourceService value record layout");

    const auto& chunk = value.at("chunkEntry");
    result.chunk_stride = offset(chunk, "stride", 64);
    result.chunk_base_pointer_offset = offset(chunk, "basePointerOffset", 64);
    result.chunk_size_offset = offset(chunk, "sizeOffset", 64);
    if (result.chunk_stride != sizeof(std::uintptr_t) + sizeof(std::uint64_t) ||
        result.chunk_base_pointer_offset != 0 || result.chunk_size_offset != sizeof(std::uintptr_t))
        throw std::runtime_error("unsupported ResourceService chunk layout");

    result.maximum_entries = offset(value, "maximumEntries", 1u << 20);
    result.maximum_chunks = offset(value, "maximumChunks", 1u << 16);
    result.maximum_resource_bytes = offset(value, "maximumResourceBytes", 256u << 20);
    if (!result.resource_service_id_callback_rva || result.resource_service_id_callback_rva >= image_size ||
        !result.resource_service_handle_callback_rva || result.resource_service_handle_callback_rva >= image_size ||
        result.bucket_count_offset + sizeof(std::uint32_t) > result.map_header_size ||
        result.value_count_offset + sizeof(std::uint32_t) > result.map_header_size ||
        result.key_count_offset + sizeof(std::uint32_t) > result.map_header_size ||
        result.bucket_rel32_offset + sizeof(std::int32_t) > result.map_header_size ||
        result.keys_rel32_offset + sizeof(std::int32_t) > result.map_header_size ||
        result.values_rel32_offset + sizeof(std::int32_t) > result.map_header_size || !result.maximum_entries ||
        !result.maximum_chunks || !result.maximum_resource_bytes)
        throw std::runtime_error("incomplete ResourceService profile layout");
    if (value.contains("itemIdMap")) {
        const auto& model = value.at("itemIdMap");
        const auto& provenance = candidate.at("provenance");
        if (model.at("id") != "original-item-id-map-v1" || model.at("registry") != "g38_items::ItemRegistry" ||
            model.at("targetType") != "keen::ItemInfo" || !provenance.value("itemIdMapValidated", false) ||
            !model.at("source").is_string() || model.at("source").get_ref<const std::string&>().empty() ||
            !provenance.at("itemIdMapEvidence").is_string() ||
            provenance.at("itemIdMapEvidence").get_ref<const std::string&>().empty())
            throw std::runtime_error("unproven original ItemRegistry map contract");
        auto& item = result.item_map;
        item.type_hash = static_cast<std::uint32_t>(offset(model, "targetHash", UINT32_MAX));
        item.part_index = static_cast<std::uint32_t>(offset(model, "partIndex", UINT32_MAX));
        item.root_size = offset(model, "targetSize", result.maximum_resource_bytes);
        item.item_id_offset = offset(model, "itemIdOffset", result.maximum_resource_bytes);
        item.guid_offset = offset(model, "guidOffset", result.maximum_resource_bytes);
        item.map_offset = offset(model, "mapOffset", 0x1000000);
        item.header_size = offset(model, "headerSize", 128);
        item.bits_offset = offset(model, "bitsPointerOffset", 128);
        item.capacity_offset = offset(model, "capacityOffset", 128);
        item.keys_offset = offset(model, "keysPointerOffset", 128);
        item.values_offset = offset(model, "valuesPointerOffset", 128);
        item.count_offset = offset(model, "countOffset", 128);
        item.maximum_capacity = offset(model, "maximumCapacity", 1u << 20);
        item.maximum_probes = offset(model, "maximumProbes", 256);
        if (!item.type_hash || item.root_size < 20 || item.item_id_offset > item.root_size - 4 ||
            item.guid_offset > item.root_size - 16 || item.item_id_offset % 4 || item.header_size < 8 ||
            item.bits_offset > item.header_size - 8 || item.capacity_offset > item.header_size - 8 ||
            item.keys_offset > item.header_size - 8 || item.values_offset > item.header_size - 8 ||
            item.count_offset > item.header_size - 4 || !item.maximum_capacity || !item.maximum_probes ||
            item.part_index != 0)
            throw std::runtime_error("invalid original ItemRegistry map contract");
        item.enabled = true;
    }
    return result;
}

void exact_keys(const json& value, std::initializer_list<const char*> keys) {
    if (!value.is_object() || value.size() != keys.size())
        throw std::runtime_error("invalid profile object keys");
    for (const char* key : keys)
        if (!value.contains(key))
            throw std::runtime_error(std::string("missing profile key: ") + key);
}
void nonempty(const json& value) {
    if (!value.is_string() || value.get_ref<const std::string&>().empty())
        throw std::runtime_error("profile evidence must be a nonempty string");
}
CallRecipes parse_calls(const json& profile, std::size_t image_size, bool write) {
    CallRecipes result{};
    if (!profile.contains("engineCalls"))
        return result;
    const auto& calls = profile.at("engineCalls");
    if (!calls.is_object() || (!calls.empty() && !write))
        throw std::runtime_error("engineCalls need an enabled write gate");
    for (const auto& [name, value] : calls.items()) {
        std::uint32_t id = 0;
        if (name == "PropSpawnSubmit")
            id = static_cast<std::uint32_t>(CallRecipeId::PropSpawnSubmit);
        else if (name == "PropDestroySubmit")
            id = static_cast<std::uint32_t>(CallRecipeId::PropDestroySubmit);
        else if (name == "ImpactSameEntity")
            id = static_cast<std::uint32_t>(CallRecipeId::ImpactSameEntity);
        else
            throw std::runtime_error("unknown engine call recipe: " + name);
        exact_keys(value, {"id", "argBytes", "resultBits", "ranges", "review"});
        if (offset(value, "id", kCallRecipes) != id)
            throw std::runtime_error("recipe slot/id mismatch");
        auto& r = result.recipe[id - 1];
        r.id = id;
        const auto& args = value.at("argBytes");
        if (!args.is_array() || args.size() > kCallArguments)
            throw std::runtime_error("invalid recipe argBytes");
        r.arg_count = static_cast<std::uint32_t>(args.size());
        for (std::size_t i = 0; i < args.size(); ++i) {
            if (!args[i].is_number_unsigned() || args[i].get<std::uint64_t>() > UINT32_MAX)
                throw std::runtime_error("invalid recipe argument size");
            r.arg_bytes[i] = args[i].get<std::uint32_t>();
        }
        const auto bits = offset(value, "resultBits", 64);
        if (bits != 0 && bits != 8 && bits != 16 && bits != 32 && bits != 64)
            throw std::runtime_error("invalid recipe resultBits");
        r.result_bits = static_cast<std::uint32_t>(bits);
        const auto& ranges = value.at("ranges");
        if (!ranges.is_array() || ranges.empty() || ranges.size() > kCallRanges)
            throw std::runtime_error("invalid recipe ranges");
        r.range_count = static_cast<std::uint32_t>(ranges.size());
        std::size_t total = 0;
        for (std::size_t i = 0; i < ranges.size(); ++i) {
            const auto& input = ranges[i];
            exact_keys(input, {"rva", "size", "original_sha256"});
            auto& range = r.ranges[i];
            range.rva = offset(input, "rva", image_size - 1);
            range.size = offset(input, "size", kCallCodeBytes);
            if (!range.size || range.size > image_size - range.rva || range.size > kCallCodeBytes - total ||
                !hex64(input.at("original_sha256").get<std::string>()))
                throw std::runtime_error("invalid recipe range or digest");
            total += range.size;
            for (std::size_t j = 0; j < i; ++j) {
                const auto& other = r.ranges[j];
                if (range.rva < other.rva + other.size && other.rva < range.rva + range.size)
                    throw std::runtime_error("overlapping recipe ranges");
            }
        }
        const auto& review = value.at("review");
        exact_keys(review, {"sfSource", "sfInHold", "locks", "allocators", "threadState", "stackBuffersMovedToHeap",
                            "boundedLoops"});
        nonempty(review.at("sfSource"));
        if (review.at("sfInHold") != true)
            throw std::runtime_error("recipe not reviewed inside SF's Scene hold");
        for (const char* key : {"locks", "allocators", "stackBuffersMovedToHeap", "boundedLoops"}) {
            const auto& strings = review.at(key);
            if (!strings.is_array())
                throw std::runtime_error("recipe review strings must be an array");
            for (const auto& s : strings)
                if (!s.is_string())
                    throw std::runtime_error("invalid recipe review string");
        }
        const auto& state = review.at("threadState");
        exact_keys(state, {"mxcsr", "engineTls"});
        nonempty(state.at("mxcsr"));
        nonempty(state.at("engineTls"));
    }
    return result;
}
std::uint32_t fnv(std::string_view bytes) {
    std::uint32_t result = 2166136261u;
    for (unsigned char c : bytes)
        result = (result ^ c) * 16777619u;
    return result;
}
ServiceLayout parse_services(const json& profile, std::size_t image_size, bool write) {
    ServiceLayout s{};
    if (!profile.contains("serviceLayout") || profile.at("serviceLayout").is_null())
        return s;
    const auto& m = profile.at("serviceLayout");
    if (!write || m.at("id") != "engine-named-plain-services-v1")
        throw std::runtime_error("named services unavailable");
    s.records = offset(m, "recordsPointerOffset", 0x10000000);
    s.record_count = offset(m, "recordCountOffset", 0x10000000);
    s.stride = offset(m, "recordStride", 0x10000000);
    s.record_hash = offset(m, "recordHashOffset", 0x10000000);
    s.normal = offset(m, "recordNormalPointerOffset", 0x10000000);
    s.alternate = offset(m, "recordAlternatePointerOffset", 0x10000000);
    s.map_bits = offset(m, "mapBitsOffset", 0x10000000);
    s.map_capacity = offset(m, "mapCapacityOffset", 0x10000000);
    s.map_keys = offset(m, "mapKeysOffset", 0x10000000);
    s.map_values = offset(m, "mapValuesOffset", 0x10000000);
    s.map_count = offset(m, "mapCountOffset", 0x10000000);
    s.maximum_records = offset(m, "maximumRecords", 0x10000000);
    s.maximum_capacity = offset(m, "maximumMapCapacity", 0x10000000);
    s.systems = offset(m, "systemsOffset", 0x10000000);
    s.system_count = offset(m, "systemCountOffset", 0x10000000);
    s.system_stride = offset(m, "systemStride", 0x10000000);
    s.normal_bindings = offset(m, "systemNormalBindingsOffset", 0x10000000);
    s.alternate_bindings = offset(m, "systemAlternateBindingsOffset", 0x10000000);
    s.normal_count = offset(m, "systemNormalCountOffset", 0x10000000);
    s.alternate_count = offset(m, "systemAlternateCountOffset", 0x10000000);
    s.maximum_systems = offset(m, "maximumSystems", 0x10000000);
    if (!s.maximum_records || s.maximum_records > 1024 || !s.maximum_capacity || s.maximum_capacity > 4096 ||
        s.stride < sizeof(std::uintptr_t) + sizeof(std::uint64_t) || s.normal > s.stride - 8 ||
        s.alternate > s.stride - 8 || s.record_hash > s.stride - 4)
        throw std::runtime_error("invalid named service record layout");
    constexpr std::size_t window = 64 * sizeof(std::uintptr_t);
    if (!s.maximum_systems || s.maximum_systems > 2048 || s.system_stride < window ||
        s.normal_bindings > s.system_stride - window || s.alternate_bindings > s.system_stride - window ||
        s.normal_count >= s.system_stride || s.alternate_count >= s.system_stride)
        throw std::runtime_error("invalid named service system layout");
    const auto& contracts = m.at("contracts");
    if (!contracts.is_array() || contracts.size() > kServiceContracts)
        throw std::runtime_error("invalid named service contracts");
    std::set<std::string> keys;
    for (const auto& input : contracts) {
        const auto key = input.at("key").get<std::string>();
        if (key.empty() || key.size() >= kServiceKeyBytes || !keys.insert(key).second ||
            !std::all_of(key.begin(), key.end(), [](unsigned char c) { return c >= 0x21 && c <= 0x7e; }))
            throw std::runtime_error("invalid or ambiguous service selector");
        auto& c = s.contracts[s.contract_count++];
        std::copy(key.begin(), key.end(), c.key.begin());
        c.key_size = static_cast<std::uint32_t>(key.size());
        c.key_hash = fnv(key);
        c.type_hash = fnv("keen::" + key);
        c.size = static_cast<std::uint32_t>(offset(input, "size", 65536));
        if (!c.size || input.at("qualifiedType") != "keen::" + key || !input.value("plainData", false) ||
            input.at("scope") != "host-world-shared" || offset(input, "qualifiedHash", UINT32_MAX) != c.type_hash)
            throw std::runtime_error("no matching original plain-data service contract");
        c.descriptor = static_cast<std::uint32_t>(offset(input, "mutableSystemDescriptorRva", image_size - 1));
        c.function = static_cast<std::uint32_t>(offset(input, "mutableSystemFunctionRva", image_size - 1));
        c.metadata = static_cast<std::uint32_t>(offset(input, "metadataRva", image_size - 1));
        c.metadata_slot = static_cast<std::uint32_t>(offset(input, "registrySlotRva", image_size - 1));
        if (!c.descriptor || !c.function || !c.metadata || !c.metadata_slot)
            throw std::runtime_error("zero service contract RVA");
    }
    s.enabled = true;
    return s;
}

// Reject duplicates before nlohmann's object map can discard them, with
// explicit work/depth bounds.
json parse(const std::string& text) {
    std::vector<std::set<std::string>> objects;
    std::size_t events = 0;
    return json::parse(text, [&](int depth, json::parse_event_t event, json& value) {
        if (depth > 32 || ++events > 65536)
            throw std::runtime_error("profile JSON nesting/work limit exceeded");
        if (event == json::parse_event_t::object_start)
            objects.emplace_back();
        else if (event == json::parse_event_t::key && !objects.back().insert(value.get<std::string>()).second)
            throw std::runtime_error("duplicate profile JSON key: " + value.get<std::string>());
        else if (event == json::parse_event_t::object_end)
            objects.pop_back();
        return true;
    });
}
// Schema primitives: integers are unsigned, exact and never silently truncated;
// strings cannot hide NULs.
void primitives(const json& value) {
    if (value.is_number() && !value.is_number_unsigned())
        throw std::runtime_error("profile numbers must be unsigned integers");
    if (value.is_string() && value.get_ref<const std::string&>().find('\0') != std::string::npos)
        throw std::runtime_error("profile string contains NUL");
    if (value.is_object()) {
        for (const auto& [key, child] : value.items()) {
            if (key.find('\0') != std::string::npos)
                throw std::runtime_error("profile key contains NUL");
            primitives(child);
        }
    } else if (value.is_array())
        for (const auto& child : value)
            primitives(child);
}
} // namespace

const char* ProfileCatalog::keep(std::string value) {
    strings_.push_back(std::move(value));
    return strings_.back().c_str();
}
Selection ProfileCatalog::load(const std::filesystem::path& directory, const ImageFacts& image,
                               const std::string& label) {
    profiles_.clear();
    leaves_.clear();
    strings_.clear();
    error_.clear();
    try {
        // A package without the data says so in plain words (never a raw OS
        // error with the player's install path).
        std::error_code missing;
        if (!std::filesystem::is_directory(directory, missing))
            throw std::runtime_error(label + " is missing; repair or reinstall Kiln");
        std::vector<std::filesystem::path> files;
        std::size_t entries = 0;
        for (const auto& entry : std::filesystem::directory_iterator(directory)) {
            if (++entries > 512)
                throw std::runtime_error("profile directory entry limit exceeded");
            if (entry.path().extension() != ".json")
                continue;
            if (entry.is_symlink() || !entry.is_regular_file())
                throw std::runtime_error("profile is not a regular file");
            files.push_back(entry.path());
            if (files.size() > 256)
                throw std::runtime_error("profile file count limit exceeded");
        }
        if (files.empty())
            throw std::runtime_error(label + " has no engine profiles; repair or reinstall Kiln");
        std::sort(files.begin(), files.end());
        std::size_t total = 0;
        for (const auto& file : files) {
            // UTF-8 on every platform: path::string() can throw on Windows for
            // a name outside the ANSI code page.
            const auto name_bytes = file.filename().u8string();
            const std::string name(name_bytes.begin(), name_bytes.end());
            error_ = "engine profile " + name + ": ";
            constexpr std::size_t max_bytes = 1u << 20;
            if (std::filesystem::file_size(file) > max_bytes)
                throw std::runtime_error("file exceeds 1 MiB");
            std::ifstream in(file, std::ios::binary);
            if (!in)
                throw std::runtime_error("cannot open file");
            std::string raw(max_bytes + 1, '\0');
            in.read(raw.data(), static_cast<std::streamsize>(raw.size()));
            raw.resize(static_cast<std::size_t>(in.gcount()));
            if (in.bad() || raw.size() > max_bytes)
                throw std::runtime_error("file unreadable or exceeds 1 MiB");
            total += raw.size();
            if (total > 16u << 20)
                throw std::runtime_error("catalog exceeds 16 MiB");
            const auto doc = parse(raw);
            primitives(doc);
            // Identity first (select()'s exact fields): a profile of another exe
            // can never be this image's match, so an old or foreign file there
            // does not hold this build. Unreadable identity holds.
            const auto target = doc.at("target").get<std::string>();
            const auto& identity = doc.at("image");
            const auto sha = identity.at("sha256").get<std::string>();
            const auto timestamp = offset(identity, "timestamp", UINT32_MAX);
            const auto size = offset(identity, "size", UINT32_MAX);
            if (target != image.target || sha != image.sha256 || timestamp != image.timestamp ||
                size != image.size_of_image)
                continue;
            Profile p{};
            p.schema_version = static_cast<std::uint32_t>(offset(doc, "schemaVersion", 2));
            if (!p.schema_version)
                throw std::runtime_error("unsupported profile schema");
            const auto id = doc.at("id").get<std::string>();
            if (id.empty() || id.starts_with("beta_") || name.starts_with("beta_"))
                throw std::runtime_error("empty or beta profile id");
            if (target != "enshrouded.exe" && target != "enshrouded_server.exe")
                throw std::runtime_error("unsupported profile target");
            if (!hex64(sha))
                throw std::runtime_error("invalid image sha256");
            p.timestamp = static_cast<std::uint32_t>(timestamp);
            p.size_of_image = static_cast<std::uint32_t>(size);
            if (p.size_of_image < 64)
                throw std::runtime_error("image too small for PE headers");
            p.archive_format = static_cast<std::uint32_t>(offset(doc, "kfcFormat", 4));
            const auto& provenance = doc.at("provenance");
            if (p.archive_format != 4 || provenance.at("status") != "read-validated" ||
                !provenance.value("resourceReadValidated", false))
                throw std::runtime_error("not an exact-image read-validated KFC4 profile");
            p.layout = parse_engine(doc, p.size_of_image, p.sections);
            p.layout.resource = parse_resource(doc, p.size_of_image);
            p.sections |= KILN_ENGINE_SECTION_RESOURCE_READ;
            if (p.layout.resource.item_map.enabled)
                p.sections |= KILN_ENGINE_SECTION_ITEM_ID_MAP;
            p.layout.calls = parse_calls(doc, p.size_of_image, p.layout.write.enabled);
            p.layout.services = parse_services(doc, p.size_of_image, p.layout.write.enabled);
            p.id = keep(id);
            p.target = keep(target);
            p.sha256 = keep(sha);
            auto model = doc.value("attributeCalculationModel", std::string{});
            const auto evidence = provenance.find("attributeCalculationEvidence");
            if (model != "attribute-command-v1" || evidence == provenance.end() || !evidence->is_string() ||
                evidence->get_ref<const std::string&>().empty())
                model.clear();
            p.attribute_calculation_model = keep(std::move(model));
            std::vector<Leaf> leaves;
            auto visit = [&](auto&& self, const json& value, const std::string& key) -> void {
                if (value.is_object()) {
                    for (const auto& [name, child] : value.items()) {
                        if (key.empty() && name == "engineCalls")
                            continue;
                        self(self, child, key.empty() ? name : key + "." + name);
                    }
                } else if (value.is_array()) {
                    for (std::size_t i = 0; i < value.size(); ++i)
                        self(self, value[i], key + "." + std::to_string(i));
                } else {
                    Leaf leaf{keep(key), LeafKind::Null, 0, nullptr};
                    if (value.is_boolean()) {
                        leaf.kind = LeafKind::Bool;
                        leaf.value = value.get<bool>();
                    } else if (value.is_number_unsigned()) {
                        leaf.kind = LeafKind::U64;
                        leaf.value = value.get<std::uint64_t>();
                    } else if (value.is_string()) {
                        leaf.kind = LeafKind::Text;
                        leaf.text = keep(value.get<std::string>());
                    }
                    leaves.push_back(leaf);
                }
            };
            visit(visit, doc, "");
            std::sort(leaves.begin(), leaves.end(),
                      [](const Leaf& a, const Leaf& b) { return std::string_view(a.key) < b.key; });
            leaves_.push_back(std::move(leaves));
            p.leaves = leaves_.back().data();
            p.leaf_count = leaves_.back().size();
            profiles_.push_back(p);
        }
        error_.clear();
        return select(image, profiles_.data(), profiles_.size());
    } catch (const std::exception& e) {
        profiles_.clear();
        leaves_.clear();
        strings_.clear();
        error_ = (error_.empty() ? "engine profile catalog: " : error_) + e.what();
        return {static_cast<std::uint32_t>(image.headers ? KILN_ENGINE_UNKNOWN_BUILD : KILN_ENGINE_UNIDENTIFIED), nullptr,
                error_.c_str()};
    }
}
Selection ProfileCatalog::load(const KilnApi* api, const ImageFacts& image) {
    try {
        if (!api || api->size < offsetof(KilnApi, path) + sizeof(api->path) || !api->path)
            throw std::runtime_error("core has no runtime profile path");
        char buffer[32768]{};
        std::size_t length = 0;
        if (api->path(KILN_PATH_KILN, buffer, sizeof buffer, &length) != KILN_OK || !length || length > sizeof buffer)
            throw std::runtime_error("core could not read runtime profile path");
        if (std::find(buffer, buffer + length, '\0') != buffer + length)
            throw std::runtime_error("invalid runtime profile path");
        const auto side = image.target == "enshrouded.exe"          ? "client"
                          : image.target == "enshrouded_server.exe" ? "server"
                                                                    : "";
        if (!*side)
            throw std::runtime_error("unidentified runtime profile target");
        const auto selected =
            load(std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(buffer), length)) / "sigdb" /
                     "engine" / side,
                 image, std::string("kiln/sigdb/engine/") + side);
        if (!selected.profile)
            return selected;
        length = 0;
        if (api->path(KILN_PATH_GAME, buffer, sizeof buffer, &length) != KILN_OK || !length || length > sizeof buffer ||
            std::find(buffer, buffer + length, '\0') != buffer + length)
            throw std::runtime_error("core could not read executable path for profile witnesses");
        validate_profile_image(*selected.profile,
                               std::filesystem::path(std::u8string(reinterpret_cast<const char8_t*>(buffer), length)) /
                                   image.target);
        return selected;
    } catch (const std::exception& e) {
        profiles_.clear();
        leaves_.clear();
        strings_.clear();
        error_ = std::string("engine profile catalog: ") + e.what();
        return {static_cast<std::uint32_t>(image.headers ? KILN_ENGINE_UNKNOWN_BUILD : KILN_ENGINE_UNIDENTIFIED), nullptr,
                error_.c_str()};
    }
}
} // namespace kiln::engine
