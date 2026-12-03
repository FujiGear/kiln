// SPDX-License-Identifier: MIT
// Exercise the production screen writer on host fixture bytes, including a lost writer-only capture.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "kiln_api.h"
#if __has_include("record_layout.h")
#include "record_layout.h"
namespace records = kiln::skills::records;
#endif

namespace {
std::string missing;
constexpr int64_t L_records = 0x100, L_record = 0x44;
KilnResult KILN_CALL constant(KilnStr key, int64_t* out) {
    const std::string name(key.ptr, key.len);
    if (name == missing) return KILN_ERR_NOT_FOUND;
    const std::pair<const char*, int64_t> values[] = {
        {"skills/ui.records", L_records}, {"skills/ui.record_size", L_record},
        {"skills/ui.map_cap", 16}, {"skills/ui.map_values", 64},
        {"skills/ui.records_bits_at", L_records + 8}, {"skills/ui.records_cap_at", L_records + 16},
        {"skills/ui.records_keys_at", L_records + 40}, {"skills/ui.records_values_at", L_records + 64},
        {"skills/ui.rec_level", 0x41}, {"skills/ui.rec_low", 0x42}, {"skills/ui.rec_unlocked", 0x43}};
    for (const auto& [key, value] : values) if (name == key) return *out = value, KILN_OK;
    return KILN_ERR_NOT_FOUND;
}
const KilnApi api = [] { KilnApi a{}; a.constant = constant; return a; }();
const KilnApi* g_api = &api;
uint8_t level_of(uint64_t, uint32_t) { return 3; }
#include "record_writer_under_test.h"
template<class T> void put(std::vector<uint8_t>& bytes, size_t at, T value) { std::memcpy(bytes.data() + at, &value, sizeof value); }
}
int main() {
    std::vector<uint8_t> play(0x200), record(L_record, 0xcc);
    uint64_t bits = 1;
    uint32_t key = 42;
    put(play, L_records + 8, &bits); put(play, L_records + 16, uint64_t{1});
    put(play, L_records + 40, &key); put(play, L_records + 64, record.data());
    assert(write_records(reinterpret_cast<uintptr_t>(play.data()), &key, 1, 7));
    assert(record[0x41] == 3 && record[0x42] == 0 && record[0x43] == 1);
    const std::vector<uint8_t> before(L_record, 0xcc);
    for (const char* name : {"skills/ui.rec_low", "skills/ui.rec_level", "skills/ui.rec_unlocked",
                           "skills/ui.record_size", "skills/ui.records_bits_at", "skills/ui.records_cap_at",
                           "skills/ui.records_keys_at", "skills/ui.records_values_at"}) {
        missing = name; record = before;
        assert(!write_records(reinterpret_cast<uintptr_t>(play.data()), &key, 1, 7));
        assert(record == before);
    }
    // A writer-only capture must not enter the read-only view's map resolver.
#if __has_include("record_layout.h")
    missing = "skills/ui.rec_low";
    assert(kiln::skills::records::resolve_map(g_api).ok());
#endif
    std::puts("record layout: 19 checks passed; missing captures refuse only the screen writer before any write");
}
