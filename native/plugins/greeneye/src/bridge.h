// SPDX-License-Identifier: MIT
// kiln_greeneye_bridge (since 0.2.0-dev.32.17; native/core/abi/kiln_greeneye.h): a Greeneye mod reaches Kiln with its
// GreeneyeHost token. The pure part, shared by plugin.cpp/hot.cpp and tests/bridge_test.cpp: the tokens kiln-greeneye
// handed out (each generation's GreeneyeHost.token -> its mod's id) and the answer.
#pragma once
#include <cstring>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <string>

#include "kiln_greeneye.h"

namespace kgreeneye::bridge {

// Every token handed to a mod, with the mod's id. A generation is never unloaded, so its token stays registered for the
// life of the process. Its own lock, taken alone (never while another of the plugin's locks is held, nor while calling
// out), so a mod may call the bridge from any thread, also while a reload holds the hook owner's locks.
class Tokens {
public:
    void add(const void* token, const std::string& mod_id) {
        if (!token) return;
        std::unique_lock lock(mu_);
        ids_[token] = mod_id;
    }
    bool find(const void* token, std::string* mod_id) const {
        if (!token) return false;
        std::shared_lock lock(mu_);
        const auto it = ids_.find(token);
        if (it == ids_.end()) return false;
        if (mod_id) *mod_id = it->second;
        return true;
    }
    size_t size() const {
        std::shared_lock lock(mu_);
        return ids_.size();
    }

private:
    mutable std::shared_mutex mu_;
    std::map<const void*, std::string> ids_;
};

// The answer to kiln_greeneye_bridge(token, out): `mod_of(token, &id)` says whose token it is, `owner_of(id)` gives that
// mod's Kiln owner (0: none could be made). Any caller with at least version 1's struct is answered; the smaller of
// its size and this struct is filled, no byte past either. (A later version appends fields and writes each one only when
// `filled` covers it, so a version 1 caller keeps getting version 1's answer.)
template <class ModOf, class OwnerOf>
KilnResult answer(const void* token, KilnGreeneyeBridge* out, const KilnApi* api, ModOf&& mod_of, OwnerOf&& owner_of) {
    static_assert(sizeof(KilnGreeneyeBridge) >= KILN_GREENEYE_BRIDGE_V1_SIZE);
    if (!out || out->size < KILN_GREENEYE_BRIDGE_V1_SIZE) return KILN_ERR_INVALID_ARGUMENT;
    const uint32_t size = out->size;
    const uint32_t filled = size < sizeof(KilnGreeneyeBridge) ? size : static_cast<uint32_t>(sizeof(KilnGreeneyeBridge));
    std::memset(reinterpret_cast<unsigned char*>(out) + sizeof(uint32_t), 0, filled - sizeof(uint32_t));
    out->size = size;
    if (!token) return KILN_ERR_INVALID_ARGUMENT;
    std::string id;
    if (!mod_of(token, &id)) return KILN_ERR_NOT_FOUND;
    if (!api) return KILN_ERR_UNAVAILABLE;
    const KilnOwner owner = owner_of(id);
    if (!owner) return KILN_ERR_UNAVAILABLE;
    out->size = filled;  // version 1's fields (version, api, owner) all lie inside KILN_GREENEYE_BRIDGE_V1_SIZE
    out->version = KILN_GREENEYE_BRIDGE_VERSION;
    out->api = api;
    out->owner = owner;
    return KILN_OK;
}

}  // namespace kgreeneye::bridge
