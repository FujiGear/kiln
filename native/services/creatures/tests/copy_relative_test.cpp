// SPDX-License-Identifier: MIT
// Private template copies keep the template's arrays (refl.cpp copy_component, used by layers.cpp copy_set): a
// BlobArray or BlobString is {s32 offset from the field to its data, u32 count}, so a copy at another address must be
// re-pointed at the original's data, or it reads whatever lies next to the copy. The game's reflection records are
// built here by hand in the layout kiln.creatures reads (Layout L's defaults), with no game.
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <strings.h>
#define _strnicmp strncasecmp
#include "../refl.cpp"

namespace kcr {
const KilnApi* g_api = nullptr;
KilnOwner g_owner = 1;
uint64_t g_step = 1;
Layout L;
Fns fn;
Features F;
void logf(int, const char*, ...) {}
bool seh_read(const void* p, void* out, size_t n) {
    if (!p) return false;
    std::memcpy(out, p, n);
    return true;
}
bool seh_write(void* p, const void* in, size_t n) {
    if (!p) return false;
    std::memcpy(p, in, n);
    return true;
}
bool seh_type_by_hash(uint32_t, uintptr_t*) { return false; }
bool parse_guid(std::string_view, uint8_t*) { return false; }  // catalog.cpp's, for GUID values
std::string guid_text(const uint8_t*) { return {}; }
}  // namespace kcr

namespace {
int failures = 0;
#define CHECK(c)                                                              \
    do {                                                                      \
        if (!(c)) {                                                           \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); \
            ++failures;                                                       \
        }                                                                     \
    } while (0)

// Reflection records (type: qname +32/+40, inner +56, size +64, count +72, kind +76, fields +88; field: name +0/+8,
// type +16, offset +24, stride 48).
std::deque<std::string> names;
std::deque<std::vector<uint8_t>> records;

template <class T>
void put(std::vector<uint8_t>& b, size_t at, T v) {
    std::memcpy(b.data() + at, &v, sizeof v);
}

struct F {
    const char* name;
    uintptr_t type;
    uint64_t offset;
};

uintptr_t type(const char* name, uint32_t kind, uint32_t size, uint32_t count = 0, uintptr_t inner = 0,
               std::vector<F> fields = {}) {
    auto& qn = names.emplace_back(name);
    auto& fr = records.emplace_back(std::max<size_t>(fields.size(), 1) * 48);
    for (size_t i = 0; i < fields.size(); ++i) {
        auto& fname = names.emplace_back(fields[i].name);
        put(fr, i * 48 + 0, reinterpret_cast<uintptr_t>(fname.data()));
        put(fr, i * 48 + 8, static_cast<uint64_t>(fname.size()));
        put(fr, i * 48 + 16, fields[i].type);
        put(fr, i * 48 + 24, fields[i].offset);
    }
    auto& t = records.emplace_back(128);
    put(t, 32, reinterpret_cast<uintptr_t>(qn.data()));
    put(t, 40, static_cast<uint64_t>(qn.size()));
    put(t, 56, inner);
    put(t, 64, size);
    put(t, 72, kind == 0x12 ? static_cast<uint32_t>(fields.size()) : count);
    put(t, 76, kind);
    put(t, 88, fields.empty() ? uintptr_t{0} : reinterpret_cast<uintptr_t>(fr.data()));
    return reinterpret_cast<uintptr_t>(t.data());
}

// keen::ecs::Test (64 B), shaped like ActiveNpcState's tail: a float, a BlobArray, a struct with a BlobString, a fixed
// array of structs that each hold a BlobArray, an ObjectReference behind a typedef; its base is keen::ecs::Component.
kcr::TypeInfo test_type(uint32_t odd_kind = 0) {
    const uintptr_t f32 = type("keen::float32", 0x0A, 4), u32 = type("keen::uint32", 0x06, 4);
    const uintptr_t blob = type("keen::BlobArray<keen::uint32>", 0x18, 8), str = type("keen::BlobString", 0x19, 8);
    const uintptr_t ref = type("keen::ObjectReference<keen::actor::ActorSequence>", 0x1C, 16);
    const uintptr_t seq = type("keen::actor::ActorSequenceReference", 0x11, 16, 0, ref);
    const uintptr_t inner = type("keen::Inner", 0x12, 16, 0, 0, {{"x", u32, 0}, {"s", str, 8}});
    const uintptr_t elem = type("keen::Elem", 0x12, 8, 0, 0, {{"e", blob, 0}});
    const uintptr_t fixed = type("keen::StaticArray<keen::Elem,2>", 0x13, 16, 2, elem);
    const uintptr_t base = type("keen::ecs::Component", 0x12, 0);
    std::vector<F> fs{{"a", f32, 0}, {"arr", blob, 8}, {"inner", inner, 16}, {"fixed", fixed, 32}, {"ref", seq, 48}};
    if (odd_kind) fs.push_back({"odd", type("keen::Odd", odd_kind, 4), 60});
    kcr::TypeInfo t;
    t.qname = "keen::ecs::Test";
    t.size = 64;
    t.record = type("keen::ecs::Test", 0x12, 64, 0, base, fs);
    return t;
}

// Where a self-relative field at `field` points: 0 for none.
uintptr_t target(const uint8_t* field) {
    int32_t rel = 0;
    std::memcpy(&rel, field, 4);
    return rel ? reinterpret_cast<uintptr_t>(field) + static_cast<intptr_t>(rel) : 0;
}

void set_rel(uint8_t* field, const void* data, uint32_t count) {
    const int32_t rel = static_cast<int32_t>(reinterpret_cast<intptr_t>(data) - reinterpret_cast<intptr_t>(field));
    std::memcpy(field, &rel, 4);
    std::memcpy(field + 4, &count, 4);
}

void test_fields() {
    const auto t = test_type();
    std::vector<uint32_t> rel;
    std::string err;
    CHECK(kcr::relative_fields(t, &rel, &err));
    CHECK((rel == std::vector<uint32_t>{8, 24, 32, 40}));
    // a kind whose layout is unknown: no copy
    const auto odd = test_type(0x14);
    CHECK(!kcr::relative_fields(odd, &rel, &err));
    CHECK(err.find("keen::Odd") != std::string::npos);
}

void test_copy_reads_the_templates_arrays() {
    const auto t = test_type();
    // the template: its 64 bytes, then the data its arrays point at (self-relative, as in a TemplateResource)
    alignas(16) static uint8_t blob[256];
    std::memset(blob, 0, sizeof blob);
    uint8_t* tpl = blob;
    const uint32_t greet[3] = {0x11, 0x22, 0x33};
    std::memcpy(blob + 128, greet, sizeof greet);
    std::memcpy(blob + 160, "hello", 5);
    set_rel(tpl + 8, blob + 128, 3);   // arr
    set_rel(tpl + 24, blob + 160, 5);  // inner.s
    set_rel(tpl + 32, blob + 140, 1);  // fixed[0].e; fixed[1].e stays empty
    float a = 2.5f;
    std::memcpy(tpl, &a, 4);
    alignas(16) static uint8_t copy[64];
    std::vector<uint32_t> rel;
    std::string err;
    CHECK(kcr::copy_component(t, tpl, copy, &rel, &err) == KILN_OK);
    CHECK(std::memcmp(copy, tpl, 4) == 0);
    CHECK(target(copy + 8) == reinterpret_cast<uintptr_t>(blob + 128));
    CHECK(target(copy + 24) == reinterpret_cast<uintptr_t>(blob + 160));
    CHECK(target(copy + 32) == reinterpret_cast<uintptr_t>(blob + 140));
    CHECK(target(copy + 40) == 0);
    uint32_t count = 0;
    std::memcpy(&count, copy + 12, 4);
    CHECK(count == 3);
    if (const auto p = target(copy + 8)) CHECK(std::memcmp(reinterpret_cast<const void*>(p), greet, sizeof greet) == 0);
}

void test_out_of_reach() {
    const auto t = test_type();
    std::vector<uint32_t> rel;
    std::string err;
    CHECK(kcr::relative_fields(t, &rel, &err));
    alignas(16) uint8_t copy[64] = {};
    set_rel(copy + 8, copy + 40, 2);  // as copied: an offset to 32 bytes past the field
    const uint8_t before = copy[8];
    // a template 3 GB away: its arrays are out of an s32's reach from the copy
    const auto far = reinterpret_cast<const void*>(reinterpret_cast<uintptr_t>(copy) + (3ull << 30));
    CHECK(!kcr::rebase_relative(copy, far, sizeof copy, rel));
    CHECK(copy[8] == before);  // untouched
    // a field outside the copy
    CHECK(!kcr::rebase_relative(copy, copy, 16, rel));
    kcr::blank_relative(copy, sizeof copy, rel);
    CHECK(target(copy + 8) == 0);
    uint32_t count = 1;
    std::memcpy(&count, copy + 12, 4);
    CHECK(count == 0);
}
}  // namespace

int main() {
    test_fields();
    test_copy_reads_the_templates_arrays();
    test_out_of_reach();
    if (failures) {
        std::fprintf(stderr, "copy-relative-test: %d failure(s)\n", failures);
        return 1;
    }
    std::printf("copy-relative-test: OK\n");
    return 0;
}
