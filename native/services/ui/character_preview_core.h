// SPDX-License-Identifier: MIT
// Pure lifetime core. No game, GPU, OS or overlay dependencies. All public operations are serialized; only tick
// invokes the backend. Its caller must supply the verified main-loop stage (not a UI/render callback).
#pragma once
#include <cstdio>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include "services/kiln_preview.h"

namespace kpreview {
inline constexpr const char* kNoBackend = "the character preview backend is not in this build yet";

struct ProducedFrame {
    uint32_t state = KILN_PREVIEW_WAITING; // WAITING, READY or FAILED
    uint64_t fence = 0;                  // last producer AND overlay use; 0 means no outstanding use
    const char* detail = "";             // copied before returning from tick
};

// An instance owns all its resources. Creation failure leaves out=0; a failed size/produce keeps the instance owned
// by the core until retirement. set_size is called only after the previous fence completed; the future bridge must
// include every overlay reader in that fence. Backend lifetime exceeds Core's, and shutdown must drain before either
// is destroyed. No implicit destructor calls: they would run on an arbitrary thread and could free in-flight work.
struct PreviewBackend {
    virtual ~PreviewBackend() = default;
    virtual KilnResult create_instance(uint32_t width, uint32_t height, uint64_t session, uint32_t player, uint64_t& out) = 0;
    virtual void destroy_instance(uint64_t instance) = 0;
    virtual KilnResult set_size(uint64_t instance, uint32_t width, uint32_t height) = 0;
    virtual ProducedFrame produce(uint64_t instance, uint64_t frame) = 0;
    virtual bool retire_done(uint64_t fence) = 0;
};

class Core {
    struct Entry {
        KilnOwner owner = 0;
        KilnPreviewInfo info{};
        KilnHandle image = 0;
        uint64_t instance = 0, fence = 0;
        uint32_t applied_width = 0, applied_height = 0;
        bool live = true;
    };
    struct Retired { uint64_t instance, fence; };
    mutable std::mutex mu_;
    PreviewBackend* backend_;
    std::unordered_map<KilnHandle, Entry> entries_;
    std::unordered_map<KilnOwner, std::vector<KilnHandle>> owners_;
    std::unordered_set<KilnOwner> revoked_;
    std::vector<Retired> retired_;
    KilnHandle next_ = 0;
    uint64_t session_ = 0, world_ = 0;
    uint32_t player_ = 0, live_ = 0;

    static void detail(char (&out)[128], const char* text) { std::snprintf(out, sizeof out, "%s", text ? text : ""); }
    void end(Entry& e, uint32_t state, uint32_t reason, const char* text) {
        if (!e.live) return;
        e.live = false;
        --live_;
        e.info.state = state; e.info.reason = reason;
        detail(e.info.detail, text);
        if (e.instance) {
            retired_.push_back({e.instance, e.fence});
            e.instance = 0; e.fence = 0;
        }
    }
public:
    explicit Core(PreviewBackend* backend = nullptr) : backend_(backend) {}
    static bool valid_size(uint32_t w, uint32_t h) { return w >= 1 && w <= 4096 && h >= 1 && h <= 4096; }
    bool installed() const { return backend_ != nullptr; }
    uint32_t demand() const { std::lock_guard lock(mu_); return live_; }

    // world is an incarnation token, not a pointer. A changed binding ends *all* old handles, even unavailable ones.
    // An empty binding cannot later acquire a player on behalf of an old request.
    void bind(uint64_t session, uint32_t player, uint64_t world) {
        std::lock_guard lock(mu_);
        if (session_ == session && player_ == player && world_ == world) return;
        for (auto& [h, e] : entries_) end(e, KILN_PREVIEW_ENDED, KILN_PREVIEW_BINDING_CHANGED, "the client session, world or local player changed");
        session_ = session; player_ = player; world_ = world;
    }
    KilnResult create(KilnOwner owner, uint32_t w, uint32_t h, KilnHandle* out, KilnHandle image = 0) {
        if (!out) return KILN_ERR_INVALID_ARGUMENT;
        *out = 0;
        if (!valid_size(w, h)) return KILN_ERR_INVALID_ARGUMENT;
        std::lock_guard lock(mu_);
        if (revoked_.count(owner)) return KILN_ERR_REVOKED;
        Entry e;
        e.owner = owner; e.image = image;
        e.info.size = sizeof e.info;
        e.info.state = backend_ ? KILN_PREVIEW_WAITING : KILN_PREVIEW_UNAVAILABLE;
        e.info.reason = backend_ ? KILN_PREVIEW_NONE : KILN_PREVIEW_NO_BACKEND;
        e.info.width = w; e.info.height = h; e.info.session = session_; e.info.player = player_;
        detail(e.info.detail, backend_ ? "" : kNoBackend);
        const KilnHandle handle = ++next_;
        entries_.emplace(handle, e);
        owners_[owner].push_back(handle);
        ++live_;
        *out = handle;
        return KILN_OK;
    }
    KilnResult info(KilnHandle h, KilnPreviewInfo* out) const {
        if (!out || out->size < sizeof *out) return KILN_ERR_INVALID_ARGUMENT;
        std::lock_guard lock(mu_);
        const auto it = entries_.find(h);
        if (it == entries_.end()) return KILN_ERR_NOT_FOUND;
        *out = it->second.info;
        return KILN_OK;
    }
    KilnResult resize(KilnHandle h, uint32_t w, uint32_t height) {
        if (!valid_size(w, height)) return KILN_ERR_INVALID_ARGUMENT;
        std::lock_guard lock(mu_);
        const auto it = entries_.find(h);
        if (it == entries_.end()) return KILN_ERR_NOT_FOUND;
        auto& e = it->second;
        if (!e.live) return KILN_ERR_UNAVAILABLE;
        e.info.width = w; e.info.height = height;
        return KILN_OK;
    }
    KilnResult image(KilnHandle h, KilnHandle* out) const {
        if (!out) return KILN_ERR_INVALID_ARGUMENT;
        *out = 0;
        std::lock_guard lock(mu_);
        const auto it = entries_.find(h);
        if (it == entries_.end()) return KILN_ERR_NOT_FOUND;
        if (it->second.live) *out = it->second.image;
        return KILN_OK;
    }
    KilnResult release(KilnHandle h, KilnHandle* freed_image = nullptr) {
        if (freed_image) *freed_image = 0;
        std::lock_guard lock(mu_);
        const auto it = entries_.find(h);
        if (it == entries_.end()) return KILN_OK;
        auto& e = it->second;
        end(e, KILN_PREVIEW_ENDED, KILN_PREVIEW_RELEASED, "the preview was released");
        // Explicit release also makes an already failed/ended record report ENDED.
        e.info.state = KILN_PREVIEW_ENDED; e.info.reason = KILN_PREVIEW_RELEASED;
        detail(e.info.detail, "the preview was released");
        if (freed_image) *freed_image = e.image;
        e.image = 0;
        return KILN_OK;
    }
    std::vector<KilnHandle> revoke_owner(KilnOwner owner) {
        std::lock_guard lock(mu_);
        revoked_.insert(owner);
        std::vector<KilnHandle> images;
        auto it = owners_.find(owner);
        if (it == owners_.end()) return images;
        for (const auto h : it->second) {
            auto& e = entries_.at(h);
            end(e, KILN_PREVIEW_ENDED, KILN_PREVIEW_OWNER_REVOKED, "the preview owner was revoked");
            if (e.image) images.push_back(e.image);
            entries_.erase(h);
        }
        owners_.erase(it);
        return images;
    }
    KilnResult status(KilnPreviewStatus* out) const {
        if (!out || out->size < sizeof *out) return KILN_ERR_INVALID_ARGUMENT;
        std::lock_guard lock(mu_);
        *out = {};
        out->size = sizeof *out; out->installed = backend_ ? 1 : 0; out->live_handles = live_;
        detail(out->detail, backend_ ? "" : kNoBackend);
        return KILN_OK;
    }
    void tick(uint64_t frame) {
        std::lock_guard lock(mu_);
        if (!backend_) return;
        // Zero demand permits only draining previously submitted work. Once drained, no polling or backend call.
        for (auto it = retired_.begin(); it != retired_.end();) {
            if (!it->fence || backend_->retire_done(it->fence)) {
                backend_->destroy_instance(it->instance);
                it = retired_.erase(it);
            } else ++it;
        }
        if (!live_) return;
        for (auto& [h, e] : entries_) {
            if (!e.live || !e.info.session || !e.info.player) continue;
            if (!e.instance) {
                if (backend_->create_instance(e.info.width, e.info.height, e.info.session, e.info.player, e.instance) != KILN_OK || !e.instance) {
                    end(e, KILN_PREVIEW_FAILED, KILN_PREVIEW_BACKEND_FAILED, "the character preview instance could not be created");
                    continue;
                }
                e.applied_width = e.info.width; e.applied_height = e.info.height;
            }
            if (e.fence && !backend_->retire_done(e.fence)) continue;
            e.fence = 0;
            if (e.applied_width != e.info.width || e.applied_height != e.info.height) {
                if (backend_->set_size(e.instance, e.info.width, e.info.height) != KILN_OK) {
                    end(e, KILN_PREVIEW_FAILED, KILN_PREVIEW_BACKEND_FAILED, "the character preview could not be resized");
                    continue;
                }
                e.applied_width = e.info.width; e.applied_height = e.info.height;
            }
            const auto produced = backend_->produce(e.instance, frame);
            e.fence = produced.fence;
            if (produced.state != KILN_PREVIEW_WAITING && produced.state != KILN_PREVIEW_READY) {
                end(e, KILN_PREVIEW_FAILED, KILN_PREVIEW_BACKEND_FAILED,
                    produced.detail && *produced.detail ? produced.detail : "the character preview backend failed");
            } else {
                e.info.state = produced.state; e.info.reason = KILN_PREVIEW_NONE;
                detail(e.info.detail, produced.detail);
                if (produced.state == KILN_PREVIEW_READY) e.info.frame = frame;
            }
        }
    }
};
} // namespace kpreview
