// SPDX-License-Identifier: MIT
#include "../character_name.h"
#include <cstdio>
#include <string>

static int checks = 0, failures = 0, calls = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failures; std::printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)
static std::string name = "Runa";
static bool tick = true, world = true;
static KilnResult result = KILN_OK;
static KilnResult KILN_CALL read_name(KilnEntity entity, char* out, uint32_t cap, uint32_t* size) {
    ++calls;
    CHECK(entity == 2 && cap == 257);
    *size = static_cast<uint32_t>(name.size());
    if (name.size() < cap) { std::memcpy(out, name.data(), name.size()); out[name.size()] = 0; }
    return result;
}
int main() {
    KilnApi api{};
    api.on_tick_thread = [] { return tick; };
    api.world = [](uint32_t) { return world ? uintptr_t{0x1000} : uintptr_t{0}; };
    KilnItemsApi items{};
    items.header.size = sizeof items;
    items.container_name = &read_name;
    char out[300] = "dirty";
    uint32_t size = 999;
    const auto read = [&](uint32_t cap) { return kiln::players::read_character_name(&api, &items, 2, out, cap, &size); };
    CHECK(read(sizeof out) == KILN_OK && size == 4 && std::string(out) == "Runa");
    name = "A\xc3\xa9\xf0\x9f\x90\xba";
    for (uint32_t cap = 1; cap <= 8; ++cap) {
        CHECK(read(cap) == (cap > name.size() ? KILN_OK : KILN_ERR_BUFFER_TOO_SMALL));
        const std::string wanted = cap <= 1 ? "" : cap <= 3 ? "A" : cap <= 7 ? "A\xc3\xa9" : name;
        CHECK(std::string(out) == wanted && size == name.size());
    }
    CHECK(kiln::players::read_character_name(&api, &items, 2, nullptr, 0, &size) == KILN_ERR_BUFFER_TOO_SMALL && size == name.size());
    for (const std::string bad : {"", "line\n", "\x7f", "\xc0\x80", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\xe2\x80\xae", "\xe2\x81\xa6", "\xd8\x9c", "\xe2\x80\xa8", "\xef\xbf\xb9"}) {
        name = bad;
        CHECK(read(sizeof out) == KILN_ERR_NOT_FOUND && out[0] == 0 && size == 0);
    }
    name = std::string(256, 'a');
    CHECK(read(sizeof out) == KILN_OK && size == 256);
    name += "b";
    CHECK(read(sizeof out) == KILN_ERR_NOT_FOUND && !out[0]);
    name = "Runa";
    for (auto rc : {KILN_ERR_NOT_FOUND, KILN_ERR_UNAVAILABLE, KILN_ERR_INTERNAL}) {
        result = rc;
        CHECK(read(sizeof out) == rc && !out[0] && !size);
    }
    result = KILN_OK;
    const int before = calls;
    tick = false;
    CHECK(read(8) == KILN_ERR_WRONG_THREAD && !out[0]);
    tick = true; world = false;
    CHECK(read(8) == KILN_ERR_UNAVAILABLE && !out[0]);
    world = true; items.header.size = offsetof(KilnItemsApi, container_name);
    CHECK(read(8) == KILN_ERR_UNAVAILABLE && !out[0]);
    CHECK(calls == before);
    std::printf("players_character_name_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
