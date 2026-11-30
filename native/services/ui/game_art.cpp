// SPDX-License-Identifier: MIT
// kiln.ui.theme: the game's own UI art and sound events by the field names of its UI configuration. One worker reads the
// game's keen::FbUiBundle once (kiln.assets resource_read; the field offsets from the game's reflection, kiln.types, the
// way style.cpp reads the menu's colours), then for each path asked for: an art field's texture reference (`.image`, a
// keen::UiImageReference: the texture resource's GUID) and nine-slice border (`.border`, keen::UiBorder), whose pixels
// kiln.assets decodes (texture_rgba, the path the game's item icons take) into a kiln.ui image (image_load_rgba); a
// sound field's container GUID (keen::SoundContainerReference) for kiln.audio. Nothing of the game's is kept on disk or
// shipped; a field this build lacks is MISSING and the UI draws its flat fallback.
#include <windows.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include "game_art.h"
#include "image_budget.h"
#include "look_palette.h"
#include "services/kiln_assets.h"
#include "services/kiln_types.h"
#include "theme.h"
#include "ui.h"

namespace kui {
namespace {

constexpr int kDataTries = 4;          // the bundle not listed yet: asked again 5 s later, 4 times in all (as style.cpp)
constexpr uint64_t kRetryMs = 5000;
constexpr uint32_t kMaxSide = 2048;    // the chrome is at most 1024 a side; a bigger texture is decoded at a smaller mip

enum Kind : uint8_t { kArt, kSound };

struct Entry {
    Kind kind = kArt;
    uint32_t state = KILN_UI_ART_LOADING;  // KILN_UI_ART_*
    KilnHandle image = 0;
    uint32_t w = 0, h = 0;
    float border[4] = {0, 0, 0, 0};
    uint8_t guid[16] = {};
};

// Paths looked up without making a string (a widget asks every frame)
struct PathHash {
    using is_transparent = void;
    size_t operator()(std::string_view s) const { return std::hash<std::string_view>{}(s); }
};
std::mutex g_mu;
std::unordered_map<std::string, Entry, PathHash, std::equal_to<>> g_entries;
std::deque<std::string> g_queue;
bool g_worker = false;          // a worker runs (under g_mu)
int g_data = 0;                 // 0 not asked, 1 reading, 2 read, 3 not available (under g_mu)
int g_tries = 0;
uint64_t g_retry_at = 0;
std::string g_note;
std::atomic<uint32_t> g_logged_missing{0};
// Images by texture and variant: fields that share a picture (the pad families' d-pad and sticks) load it once
struct Loaded {
    KilnHandle image;
    uint32_t w, h;
};
std::unordered_map<std::string, Loaded> g_by_texture;  // under g_mu

// the worker's copy of the bundle and its reflection (worker only once read)
std::vector<uint8_t> g_bundle;
const KilnTypesApi* g_tp = nullptr;
const KilnType* g_type = nullptr;

const KilnAssetsApi* assets() {
    return g_api ? static_cast<const KilnAssetsApi*>(g_api->service(KilnStr{KILN_ASSETS_SERVICE, sizeof(KILN_ASSETS_SERVICE) - 1}, 1)) : nullptr;
}
const KilnTypesApi* types() {
    const auto* tp = g_api ? static_cast<const KilnTypesApi*>(g_api->service(KilnStr{KILN_TYPES_SERVICE, sizeof(KILN_TYPES_SERVICE) - 1}, 1)) : nullptr;
    if (!tp || tp->header.size < offsetof(KilnTypesApi, type_field) + sizeof(void*) || !tp->type_by_name || !tp->type_info || !tp->type_field)
        return nullptr;
    return tp;
}

// Reads the bundle: 2 read, 0 not listed yet (ask again), 3 not available; `why` when not read.
int read_bundle(std::string& why) {
    const auto* tp = types();
    if (!tp) return why = "kiln.types unavailable", 3;
    const auto* a = assets();
    if (!a) return why = "kiln.assets unavailable", 3;
    static const char kBundle[] = "keen::FbUiBundle";
    const KilnType* bundle = tp->type_by_name(KilnStr{kBundle, sizeof(kBundle) - 1});
    if (!bundle) return why = "the game's reflection has no keen::FbUiBundle", 3;
    KilnTypeInfo bi{};
    bi.size = sizeof bi;
    if (tp->type_info(bundle, &bi) != KILN_OK) return why = "keen::FbUiBundle unreadable", 3;
    KilnAssetKey keys[4]{};
    size_t n = 0;
    const uint32_t hash = bi.hash ? bi.hash : look::fnv1a(kBundle);
    if (a->resource_list(hash, keys, 4, &n) != KILN_OK || n == 0) return why = "no keen::FbUiBundle resource yet", 0;
    size_t len = 0;
    a->resource_read(&keys[0], nullptr, 0, &len);
    if (len < bi.type_size || len > (16u << 20)) return why = "keen::FbUiBundle unreadable", 3;
    std::vector<uint8_t> res(len);
    if (a->resource_read(&keys[0], res.data(), res.size(), &len) != KILN_OK || len < bi.type_size) return why = "keen::FbUiBundle unreadable", 3;
    g_bundle.swap(res);
    g_tp = tp;
    g_type = bundle;
    return 2;
}

bool field(const std::string& path, size_t bytes, void* out) {
    uint64_t at = 0;
    if (!bundle_field_offset(g_tp, g_type, path.c_str(), &at) || at > g_bundle.size() || bytes > g_bundle.size() - at) return false;
    std::memcpy(out, g_bundle.data() + at, bytes);
    return true;
}

// Resolves one entry (worker, outside the lock). For art: the texture's pixels into a kiln.ui image.
Entry resolve(const std::string& asked, Kind kind) {
    Entry e;
    e.kind = kind;
    std::string_view field_part;
    const art::Variant variant = art::variant_of(asked, &field_part);
    const std::string path(field_part);
    if (kind == kSound) {
        e.state = field(path, 16, e.guid) && !art::empty_guid(e.guid) ? KILN_UI_ART_READY : KILN_UI_ART_MISSING;
        return e;
    }
    if (!field(path + ".image", 16, e.guid) || art::empty_guid(e.guid)) {
        e.state = KILN_UI_ART_MISSING;
        return e;
    }
    float b[4] = {0, 0, 0, 0};
    if (field(path + ".border.left", 4, &b[0]) && field(path + ".border.top", 4, &b[1]) && field(path + ".border.right", 4, &b[2]) &&
        field(path + ".border.bottom", 4, &b[3]) && art::sane_border(b))
        std::memcpy(e.border, b, sizeof b);
    const auto* a = assets();
    if (!a || a->header.size < offsetof(KilnAssetsApi, texture_rgba) + sizeof(void*) || !a->texture_rgba) {
        e.state = KILN_UI_ART_FAILED;
        return e;
    }
    const std::string texture_key = art::guid_text(e.guid) + (variant == art::Variant::grey ? "#grey" : "");
    {
        std::lock_guard lk(g_mu);
        auto it = g_by_texture.find(texture_key);
        if (it != g_by_texture.end()) {
            e.image = it->second.image, e.w = it->second.w, e.h = it->second.h;
            e.state = KILN_UI_ART_READY;
            return e;
        }
    }
    KilnAssetKey key{};
    std::memcpy(key.guid, e.guid, 16);
    key.type = KILN_ASSET_TYPE_UI_TEXTURE;
    uint32_t w = 0, h = 0;
    const KilnResult probe = a->texture_rgba(&key, 0, nullptr, 0, &w, &h);
    if ((probe != KILN_OK && probe != KILN_ERR_BUFFER_TOO_SMALL) || !w || !h) {
        logf(KILN_LOG_WARN, "ui: the game's UI art %s (%s) could not be read (%d)", path.c_str(), art::guid_text(e.guid).c_str(),
             static_cast<int>(probe));
        e.state = KILN_UI_ART_FAILED;
        return e;
    }
    uint32_t min_side = 0;
    if (w > kMaxSide || h > kMaxSide) {  // a smaller level of a big texture
        min_side = kMaxSide;
        if (a->texture_rgba(&key, min_side, nullptr, 0, &w, &h) != KILN_ERR_BUFFER_TOO_SMALL || !w || !h) {
            e.state = KILN_UI_ART_FAILED;
            return e;
        }
    }
    std::vector<uint8_t> rgba(static_cast<size_t>(w) * h * 4);
    if (a->texture_rgba(&key, min_side, rgba.data(), rgba.size(), &w, &h) != KILN_OK) {
        e.state = KILN_UI_ART_FAILED;
        return e;
    }
    art::apply_variant(variant, rgba.data(), static_cast<size_t>(w) * h);
    e.image = image_load_rgba(g_owner, rgba.data(), w, h);
    e.w = w;
    e.h = h;
    e.state = e.image ? KILN_UI_ART_READY : KILN_UI_ART_FAILED;
    if (e.image) {
        std::lock_guard lk(g_mu);
        g_by_texture[texture_key] = {e.image, w, h};
    }
    if (!e.image) logf(KILN_LOG_WARN, "ui: the game's UI art %s was not taken as an overlay image (the image budget)", path.c_str());
    return e;
}

void work() {
    for (;;) {
        std::string path;
        Kind kind = kArt;
        {
            std::lock_guard lk(g_mu);
            if (g_data == 0 && now_ms() < g_retry_at) {  // waiting for the game to list its bundle: a later ask restarts
                g_worker = false;
                return;
            }
            if (g_queue.empty() || g_data == 3) {
                g_worker = false;
                return;
            }
            path = g_queue.front();
            auto it = g_entries.find(path);
            kind = it != g_entries.end() ? it->second.kind : kArt;
        }
        if (g_bundle.empty()) {
            std::string why;
            int st;
            {
                std::lock_guard lk(g_mu);
                g_data = 1;
                ++g_tries;
            }
            st = read_bundle(why);
            std::lock_guard lk(g_mu);
            if (st == 2) {
                g_data = 2;
                g_note.clear();
                logf(KILN_LOG_INFO, "ui: the game's UI configuration was read for its art and sounds (%zu bytes)", g_bundle.size());
            } else if (st == 0 && g_tries < kDataTries) {
                g_data = 0;
                g_note = why;
                g_retry_at = now_ms() + kRetryMs;
                continue;
            } else {
                g_data = 3;
                g_note = why;
                for (auto& [p, en] : g_entries)
                    if (en.state == KILN_UI_ART_LOADING) en.state = KILN_UI_ART_MISSING;
                g_queue.clear();
                logf(KILN_LOG_WARN, "ui: the game's UI configuration is not available (%s): Kiln's game-look UI draws flat and "
                                    "silent", why.c_str());
                g_worker = false;
                return;
            }
        }
        Entry e = resolve(path, kind);
        std::lock_guard lk(g_mu);
        if (!g_queue.empty() && g_queue.front() == path) g_queue.pop_front();
        g_entries[path] = e;
        if (e.state == KILN_UI_ART_MISSING && g_logged_missing.fetch_add(1) < 8)
            logf(KILN_LOG_INFO, "ui: the game's UI configuration has no %s on this build: its flat fallback is drawn", path.c_str());
    }
}

// Asks for a path (under g_mu): queues it and makes sure a worker runs. A path asked before costs no allocation.
Entry& ask_locked(std::string_view path, Kind kind) {
    auto it = g_entries.find(path);
    if (it == g_entries.end()) {
        it = g_entries.emplace(std::string(path), Entry{}).first;
        it->second.kind = kind;
        if (g_data == 3) it->second.state = KILN_UI_ART_MISSING;
        else g_queue.emplace_back(path);
    }
    if (!g_worker && !g_queue.empty() && g_data != 3 && now_ms() >= g_retry_at && g_api) {
        g_worker = true;
        std::thread(work).detach();
    }
    return it->second;
}

}  // namespace

KilnResult art_lookup(const char* path, size_t len, KilnUiArt* out) {
    if (!out || out->size < sizeof(KilnUiArt) || !path) return KILN_ERR_INVALID_ARGUMENT;
    const std::string_view p(path, len);
    if (!art::valid_path(p)) return KILN_ERR_INVALID_ARGUMENT;
    const uint32_t size = out->size;
    std::memset(out, 0, sizeof(KilnUiArt));
    out->size = size;
    Entry e;
    {
        std::lock_guard lk(g_mu);
        e = ask_locked(p, kArt);
    }
    out->state = e.state;
    if (e.state == KILN_UI_ART_READY) {
        const int32_t st = image_state(e.image);
        out->state = st == img::kReady ? KILN_UI_ART_READY : st == img::kWaiting ? KILN_UI_ART_LOADING : KILN_UI_ART_FAILED;
        out->image = e.image;
        out->width = e.w;
        out->height = e.h;
    }
    std::memcpy(out->border, e.border, sizeof e.border);
    std::memcpy(out->guid, e.guid, 16);
    return KILN_OK;
}

bool art_border(KilnHandle image, float border[4]) {
    if (!image) return false;
    std::lock_guard lk(g_mu);
    for (const auto& [p, e] : g_entries)
        if (e.kind == kArt && e.image == image) {
            if (e.border[0] == 0 && e.border[1] == 0 && e.border[2] == 0 && e.border[3] == 0) return false;
            std::memcpy(border, e.border, sizeof e.border);
            return true;
        }
    return false;
}

bool sound_guid(uint32_t sound, uint8_t guid[16]) {
    if (sound >= KILN_UI_SOUND_COUNT) return false;
    std::lock_guard lk(g_mu);
    const Entry e = ask_locked(art::kSoundPaths[sound], kSound);
    if (e.state != KILN_UI_ART_READY) return false;
    std::memcpy(guid, e.guid, 16);
    return true;
}

void art_preload() {
    std::lock_guard lk(g_mu);
    for (const char* p : art::kSoundPaths) ask_locked(p, kSound);
    for (const char* p : art::kArtPaths) ask_locked(p, kArt);
}

void art_status(KilnUiThemeStatus* out) {
    std::lock_guard lk(g_mu);
    out->data_state = static_cast<uint32_t>(g_data == 0 && g_tries ? 1 : g_data);
    for (const auto& [p, e] : g_entries) {
        if (e.kind == kSound) {
            if (e.state == KILN_UI_ART_READY) ++out->sounds_found;
        } else if (e.state == KILN_UI_ART_READY) {
            ++out->art_ready;
        } else if (e.state != KILN_UI_ART_LOADING) {
            ++out->art_missing;
        }
    }
    std::snprintf(out->note, sizeof out->note, "%s", g_note.c_str());
}

}  // namespace kui
