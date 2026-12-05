// SPDX-License-Identifier: MIT
// Private stop gate for auxiliary overlay work recorded on the game's other render threads.
#pragma once
#include <atomic>
#include <mutex>
#include <shared_mutex>

namespace kui::vkwork {
class Gate {
    std::shared_mutex mu_;
    std::atomic<bool> stopped_{false};
public:
    class Lease {
        std::shared_lock<std::shared_mutex> lock_;
        bool allowed_;
    public:
        Lease(std::shared_mutex& mu, const std::atomic<bool>& stopped) : lock_(mu), allowed_(!stopped.load(std::memory_order_acquire)) {}
        explicit operator bool() const { return allowed_; }
    };
    Lease enter() { return Lease(mu_, stopped_); }
    bool stopped() const { return stopped_.load(std::memory_order_acquire); }
    void stop() {
        // Wait only for CPU recording scopes to leave, never for the device. Call before publishing g_failed.
        std::unique_lock lock(mu_);
        stopped_.store(true, std::memory_order_release);
    }
};
inline Gate gate;
} // namespace kui::vkwork
