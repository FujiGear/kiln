// SPDX-License-Identifier: MIT
// kiln.ui.theme: the game's own UI art and sound events by the field names of its UI configuration. One worker reads the
// game's keen::FbUiBundle once (kiln.assets resource_read; the field offsets from the game's reflection, kiln.types, the
// way style.cpp reads the menu's colours), then for each path asked for: an art field's texture reference (`.image`, a
// keen::UiImageReference: the texture resource's GUID) and nine-slice border (`.border`, keen::UiBorder), whose pixels
// kiln.assets decodes (texture_rgba, the path the game's item icons take) into a kiln.ui image (image_load_rgba); a
// sound field's container GUID (keen::SoundContainerReference) for kiln.audio. Nothing of the game's is kept on disk or
// shipped; a field this build lacks is MISSING and the UI draws its flat fallback.
#include <windows.h>

#include <array>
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
// Paths remembered (Kiln's ~130 and what mods ask for by art_path): past it a new path answers MISSING. Images the theme
// holds for the session (never freed; the overlay's 960 are shared with item icons and mods' images: Kiln's own art and
// pad glyphs take ~120): past it a new picture is FAILED. Both logged once.
constexpr size_t kMaxPaths = 4096;
constexpr size_t kMaxImages = 384;
constexpr uint32_t kMaxLogged = 8;     // per-field log lines (missing, failed) before they stop
// A sound's entry is '~' + its path: never a valid art path, so a mod's art_path of a sound field cannot take its place
constexpr char kSoundMark = '~';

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
std::atomic<uint32_t> g_logged_missing{0}, g_logged_failed{0};
bool g_paths_full_said = false, g_images_full_said = false;  // under g_mu
// Images by texture, variant and nine-slice border: fields that share a picture (the pad families' d-pad and sticks) load
// it once; fields that share one with different borders (menu.tabHighlight, testParameters.testNineSliceTexture) get one
// image per border, so an image has exactly one border (nine_slice's default, art_border)
struct Loaded {
    KilnHandle image;
    uint32_t w, h;
};
std::unordered_map<std::string, Loaded> g_by_texture;  // under g_mu
std::unordered_map<KilnHandle, std::array<float, 4>> g_border_of;  // an image's border, none for a plain texture (g_mu)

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

// The offset of a dotted field path below the bundle and the size of the field's type, from the game's reflection (own
// fields, then base classes at offset 0, as style.cpp's field_offset walks). Worker only.
bool field_ref(const std::string& path, uint64_t* at_out, uint32_t* size_out) {
    uint64_t at = 0;
    const KilnType* t = g_type;
    size_t from = 0;
    for (;;) {
        const size_t dot = path.find('.', from);
        const std::string_view name(path.data() + from, (dot == std::string::npos ? path.size() : dot) - from);
        const KilnType* next = nullptr;
        bool found = false;
        int bases = 0;
        for (const KilnType* cur = t; cur && !found && bases < 16; ++bases) {
            KilnTypeInfo info{};
            info.size = sizeof info;
            if (g_tp->type_info(cur, &info) != KILN_OK) return false;
            for (uint32_t i = 0; i < info.field_count && i < 4096; ++i) {
                KilnTypeField f{};
                if (g_tp->type_field(cur, i, &f) != KILN_OK || !f.name.ptr || f.name.len != name.size()) continue;
                if (std::memcmp(f.name.ptr, name.data(), name.size()) == 0) {
                    at += f.offset;
                    next = f.type;
                    found = true;
                    break;
                }
            }
            cur = found ? nullptr : (info.kind == KILN_TYPE_STRUCT ? info.inner : nullptr);  // a base class sits at offset 0
        }
        if (!found || !next) return false;
        t = next;
        if (dot == std::string::npos) break;
        from = dot + 1;
    }
    KilnTypeInfo leaf{};
    leaf.size = sizeof leaf;
    if (g_tp->type_info(t, &leaf) != KILN_OK) return false;
    *at_out = at;
    *size_out = leaf.type_size;
    return true;
}

// A field's bytes, only when the reflection gives it exactly `bytes` (a texture or sound reference 16, a border's side 4):
// a field whose type changed in a game update is missing, not read as something else.
bool field(const std::string& path, size_t bytes, void* out) {
    uint64_t at = 0;
    uint32_t size = 0;
    if (!field_ref(path, &at, &size) || size != bytes || at > g_bundle.size() || bytes > g_bundle.size() - at) return false;
    std::memcpy(out, g_bundle.data() + at, bytes);
    return true;
}

// Resolves one entry (worker, outside the lock). For art: the texture's pixels into a kiln.ui image.
Entry resolve(const std::string& asked, Kind kind) {
    Entry e;
    e.kind = kind;
    if (kind == kSound) {  // '~' + the field's path
        const std::string path = asked.size() > 1 && asked[0] == kSoundMark ? asked.substr(1) : asked;
        e.state = field(path, 16, e.guid) && !art::empty_guid(e.guid) ? KILN_UI_ART_READY : KILN_UI_ART_MISSING;
        return e;
    }
    std::string_view field_part;
    const art::Variant variant = art::variant_of(asked, &field_part);
    const std::string path(field_part);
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
    std::string texture_key = art::guid_text(e.guid) + (variant == art::Variant::grey ? "#grey" : "");
    if (e.border[0] != 0 || e.border[1] != 0 || e.border[2] != 0 || e.border[3] != 0) {
        char bk[64];
        std::snprintf(bk, sizeof bk, "|%a,%a,%a,%a", e.border[0], e.border[1], e.border[2], e.border[3]);
        texture_key += bk;
    }
    {
        std::lock_guard lk(g_mu);
        auto it = g_by_texture.find(texture_key);
        if (it != g_by_texture.end()) {
            e.image = it->second.image, e.w = it->second.w, e.h = it->second.h;
            e.state = KILN_UI_ART_READY;
            return e;
        }
        if (g_by_texture.size() >= kMaxImages) {
            if (!g_images_full_said) {
                g_images_full_said = true;
                logf(KILN_LOG_WARN, "ui: kiln.ui.theme holds %zu of the game's UI pictures, its share of the overlay's images: "
                                    "%s and later new ones are not loaded (art_path asks for too many)", kMaxImages, path.c_str());
            }
            e.state = KILN_UI_ART_FAILED;
            return e;
        }
    }
    KilnAssetKey key{};
    std::memcpy(key.guid, e.guid, 16);
    key.type = KILN_ASSET_TYPE_UI_TEXTURE;
    uint32_t w = 0, h = 0;
    const KilnResult probe = a->texture_rgba(&key, 0, nullptr, 0, &w, &h);
    if ((probe != KILN_OK && probe != KILN_ERR_BUFFER_TOO_SMALL) || !w || !h) {
        const uint32_t n = g_logged_failed.fetch_add(1);
        if (n < kMaxLogged)
            logf(KILN_LOG_WARN, "ui: the game's UI art %s (%s) could not be read (%d)%s", path.c_str(), art::guid_text(e.guid).c_str(),
                 static_cast<int>(probe), n + 1 == kMaxLogged ? "; later ones are not logged (kiln.ui.theme status counts them)" : "");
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
        g_border_of[e.image] = {e.border[0], e.border[1], e.border[2], e.border[3]};
    } else if (g_logged_failed.fetch_add(1) < kMaxLogged) {
        logf(KILN_LOG_WARN, "ui: the game's UI art %s was not taken as an overlay image (the image budget)", path.c_str());
    }
    return e;
}

void work_loop();

// The worker (a detached thread: an exception leaving it would end the game). A failed allocation reading the
// configuration makes it not available for the session; one while reading a picture makes that field FAILED.
void work() {
    for (;;) {
        try {
            work_loop();
            return;
        } catch (...) {
            std::lock_guard lk(g_mu);
            if (g_bundle.empty()) {
                g_data = 3;
                g_note = "out of memory reading it";
                for (auto& [p, en] : g_entries)
                    if (en.state == KILN_UI_ART_LOADING) en.state = KILN_UI_ART_MISSING;
                g_queue.clear();
                logf(KILN_LOG_WARN, "ui: the game's UI configuration could not be read (out of memory): Kiln's game-look UI draws "
                                    "flat and silent");
                g_worker = false;
                return;
            }
            if (g_logged_failed.fetch_add(1) < kMaxLogged)
                logf(KILN_LOG_WARN, "ui: the game's UI art %s could not be read (out of memory): its flat fallback is drawn",
                     g_queue.empty() ? "?" : g_queue.front().c_str());
            if (!g_queue.empty()) {
                auto it = g_entries.find(g_queue.front());
                if (it != g_entries.end() && it->second.state == KILN_UI_ART_LOADING) it->second.state = KILN_UI_ART_FAILED;
                g_queue.pop_front();
            }
        }
    }
}

void work_loop() {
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
        if (e.state == KILN_UI_ART_MISSING) {
            const uint32_t n = g_logged_missing.fetch_add(1);
            if (n < kMaxLogged)
                logf(KILN_LOG_INFO, "ui: the game's UI configuration has no %s on this build: its flat fallback is drawn%s",
                     path.c_str() + (kind == kSound && path[0] == kSoundMark ? 1 : 0),
                     n + 1 == kMaxLogged ? "; later ones are not logged (kiln.ui.theme status counts them)" : "");
        }
    }
}

// The entry of a path asked before, else none (no allocation: a widget asks every frame). Under g_mu.
Entry* find_locked(std::string_view key) {
    auto it = g_entries.find(key);
    return it == g_entries.end() ? nullptr : &it->second;
}

// Asks for a path (under g_mu): queues it and makes sure a worker runs. A path asked before costs no allocation. Past
// kMaxPaths a new path is not kept: `scratch` (MISSING) answers for it.
Entry& ask_locked(std::string_view key, Kind kind, Entry& scratch) {
    Entry* found = find_locked(key);
    if (!found) {
        if (g_entries.size() >= kMaxPaths) {
            if (!g_paths_full_said) {
                g_paths_full_said = true;
                logf(KILN_LOG_WARN, "ui: kiln.ui.theme was asked for %zu different fields of the game's UI configuration: %.*s and "
                                    "later new ones are not looked up (missing)", kMaxPaths, static_cast<int>(key.size()), key.data());
            }
            scratch = Entry{};
            scratch.kind = kind;
            scratch.state = KILN_UI_ART_MISSING;
            return scratch;
        }
        found = &g_entries.emplace(std::string(key), Entry{}).first->second;
        found->kind = kind;
        if (g_data == 3) found->state = KILN_UI_ART_MISSING;
        else g_queue.emplace_back(key);
    }
    if (!g_worker && !g_queue.empty() && g_data != 3 && now_ms() >= g_retry_at && g_api) {
        try {
            std::thread(work).detach();
            g_worker = true;
        } catch (...) {  // no thread now (the process is out of them): a later ask tries again
        }
    }
    return *found;
}

// A sound's key: '~' + its path, made once.
const std::string& sound_key(uint32_t sound) {
    static const auto keys = [] {
        std::array<std::string, KILN_UI_SOUND_COUNT> k;
        for (uint32_t i = 0; i < KILN_UI_SOUND_COUNT; ++i) k[i] = std::string(1, kSoundMark) + art::kSoundPaths[i];
        return k;
    }();
    return keys[sound];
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
    try {
        std::lock_guard lk(g_mu);
        Entry scratch;
        e = ask_locked(p, kArt, scratch);
    } catch (...) {  // out of memory keeping the path: drawn flat this time
        e.state = KILN_UI_ART_MISSING;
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
    const auto it = g_border_of.find(image);  // one border per image (resolve's texture key holds it)
    if (it == g_border_of.end()) return false;
    const auto& b = it->second;
    if (b[0] == 0 && b[1] == 0 && b[2] == 0 && b[3] == 0) return false;
    std::memcpy(border, b.data(), sizeof(float) * 4);
    return true;
}

bool sound_guid(uint32_t sound, uint8_t guid[16]) {
    if (sound >= KILN_UI_SOUND_COUNT) return false;
    Entry e;
    try {
        std::lock_guard lk(g_mu);
        Entry scratch;
        e = ask_locked(sound_key(sound), kSound, scratch);
    } catch (...) {
        return false;
    }
    if (e.state != KILN_UI_ART_READY) return false;
    std::memcpy(guid, e.guid, 16);
    return true;
}

void art_preload() {
    try {
        std::lock_guard lk(g_mu);
        Entry scratch;
        for (uint32_t s = 0; s < KILN_UI_SOUND_COUNT; ++s) ask_locked(sound_key(s), kSound, scratch);
        for (const char* p : art::kArtPaths) ask_locked(p, kArt, scratch);
    } catch (...) {  // out of memory: the first frames ask again
    }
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
