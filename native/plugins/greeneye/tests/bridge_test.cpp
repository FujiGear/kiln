// SPDX-License-Identifier: MIT
// kiln_greeneye_bridge's logic (src/bridge.h, 0.2.0-dev.32.17): which tokens it knows, its answers and refusals, that it
// writes nothing past the caller's struct, and the token table under concurrent reloads. No Windows code runs.
#include <atomic>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "../src/bridge.h"

static int failed = 0, checks = 0;
static void check(bool ok, const char* what) {
    ++checks;
    if (!ok) std::printf("FAIL %s\n", what);
    failed += !ok;
}

namespace {
KilnApi fake_api{};
int owner_calls = 0;
std::string last_owner_id;

KilnResult ask(const kgreeneye::bridge::Tokens& tokens, const void* token, KilnGreeneyeBridge* out, const KilnApi* api = &fake_api,
               KilnOwner owner = 0x700) {
    return kgreeneye::bridge::answer(
        token, out, api, [&](const void* t, std::string* id) { return tokens.find(t, id); },
        [&](const std::string& id) {
            ++owner_calls;
            last_owner_id = id;
            return owner;
        });
}
}  // namespace

int main() {
    static_assert(sizeof(KilnGreeneyeBridge) == 24 && offsetof(KilnGreeneyeBridge, api) == 8 && offsetof(KilnGreeneyeBridge, owner) == 16);
    check(KILN_GREENEYE_BRIDGE_VERSION == 1u, "version 1");
    check(std::strcmp(KILN_GREENEYE_BRIDGE_EXPORT, "kiln_greeneye_bridge") == 0, "the export's name");
    // the smallest struct any kiln-greeneye answers is version 1's, for good: a later plugin with a larger struct still
    // answers a mod built against version 1 (the refusal is "smaller than version 1", never "smaller than mine")
    check(KILN_GREENEYE_BRIDGE_V1_SIZE == 24u && sizeof(KilnGreeneyeBridge) >= KILN_GREENEYE_BRIDGE_V1_SIZE,
          "version 1's 24 bytes are the minimum");

    kgreeneye::bridge::Tokens tokens;
    int gen1 = 0, gen2 = 0, other = 0, stranger = 0;
    tokens.add(&gen1, "worst-map");
    tokens.add(&gen2, "worst-map");  // a reload's second generation: the same mod
    tokens.add(&other, "quick-deposit");
    tokens.add(nullptr, "nobody");  // never a null token
    check(tokens.size() == 3, "three tokens, no null one");

    // a known token: the Kiln API and that mod's owner
    KilnGreeneyeBridge b{};
    b.size = sizeof b;
    check(ask(tokens, &gen1, &b) == KILN_OK, "a mod's token is answered");
    check(b.size == sizeof b && b.version == KILN_GREENEYE_BRIDGE_VERSION && b.api == &fake_api && b.owner == 0x700,
          "api, owner, version and size filled");
    check(last_owner_id == "worst-map", "the owner asked for is the token's mod");
    b = {};
    b.size = sizeof b;
    check(ask(tokens, &gen2, &b) == KILN_OK && last_owner_id == "worst-map", "every generation's token names its mod");
    check(ask(tokens, &other, &b) == KILN_OK && last_owner_id == "quick-deposit", "each mod its own owner");

    // refusals
    owner_calls = 0;
    b = {};
    b.size = sizeof b;
    b.api = &fake_api;
    b.owner = 99;
    check(ask(tokens, &stranger, &b) == KILN_ERR_NOT_FOUND, "a token kiln-greeneye never handed out is refused");
    check(b.api == nullptr && b.owner == 0 && b.size == sizeof b, "a refusal leaves api and owner 0");
    check(ask(tokens, nullptr, &b) == KILN_ERR_INVALID_ARGUMENT, "a null token is refused");
    check(owner_calls == 0, "no owner is made for a refused token");
    check(ask(tokens, &gen1, nullptr) == KILN_ERR_INVALID_ARGUMENT, "a null out is refused");
    b.size = KILN_GREENEYE_BRIDGE_V1_SIZE - 1;
    check(ask(tokens, &gen1, &b) == KILN_ERR_INVALID_ARGUMENT, "a short out is refused");
    b.size = 0;
    check(ask(tokens, &gen1, &b) == KILN_ERR_INVALID_ARGUMENT && b.size == 0, "a size of 0 is refused, nothing written");
    b = {};
    b.size = KILN_GREENEYE_BRIDGE_V1_SIZE;
    check(ask(tokens, &gen1, &b) == KILN_OK && b.size == KILN_GREENEYE_BRIDGE_V1_SIZE && b.owner == 0x700,
          "a version 1 caller is answered");
    b.size = sizeof b;
    check(ask(tokens, &gen1, &b, nullptr) == KILN_ERR_UNAVAILABLE, "no Kiln API: unavailable");
    check(ask(tokens, &gen1, &b, &fake_api, 0) == KILN_ERR_UNAVAILABLE && b.owner == 0 && b.api == nullptr,
          "no owner could be made: unavailable, nothing handed out");

    // a newer caller's larger struct: the v1 part is filled, nothing past it is written; size says what was filled
    struct {
        KilnGreeneyeBridge v1;
        unsigned char later[16];
    } big;
    std::memset(&big, 0xab, sizeof big);
    big.v1.size = sizeof big;
    check(ask(tokens, &gen1, &big.v1) == KILN_OK && big.v1.size == sizeof(KilnGreeneyeBridge) && big.v1.owner == 0x700,
          "a larger struct: v1 filled");
    bool untouched = true;
    for (const unsigned char c : big.later) untouched = untouched && c == 0xab;
    check(untouched, "nothing written past the v1 struct");
    std::memset(&big, 0xab, sizeof big);
    big.v1.size = sizeof big;
    check(ask(tokens, &stranger, &big.v1) == KILN_ERR_NOT_FOUND, "a larger struct, refused");
    untouched = true;
    for (const unsigned char c : big.later) untouched = untouched && c == 0xab;
    check(untouched && big.v1.size == sizeof big, "a refusal writes nothing past the v1 struct either, and keeps size");

    // reloads add generations while mods ask from their own threads
    std::vector<int> generations(2000);
    std::atomic<bool> stop{false};
    std::atomic<int> wrong{0};
    std::thread reloads([&] {
        for (auto& g : generations) tokens.add(&g, "hot-mod");
        stop = true;
    });
    std::vector<std::thread> askers;
    for (int i = 0; i != 4; ++i)
        askers.emplace_back([&] {
            while (!stop) {
                std::string id;
                if (!tokens.find(&gen1, &id) || id != "worst-map") ++wrong;
                if (tokens.find(&stranger, &id)) ++wrong;
            }
        });
    reloads.join();
    for (auto& t : askers) t.join();
    std::string id;
    check(wrong == 0 && tokens.find(&generations.back(), &id) && id == "hot-mod" && tokens.size() == 2003,
          "the table under concurrent adds and finds");

    std::printf("bridge_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
