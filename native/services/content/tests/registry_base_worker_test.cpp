// SPDX-License-Identifier: MIT
// The production base worker's two posting lambdas (extracted by registry_base_worker_test.sh), over the real
// ReportWriter queue: a pending catalog warm must not replace the deferred base preparation, or the reverse.
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <mutex>

#include "../registry/report_writer.h"

using kc::registry::ReportWriter;
namespace {
ReportWriter* worker = nullptr;
ReportWriter& base_worker() { return *worker; }
namespace views {
std::atomic<int> calls{0};
void warm_catalog() { ++calls; }
}  // namespace views
struct Env {
    std::function<void(std::function<void()>)> post_work;
    std::function<void()> warm_views;
};
Env make_env() {
    Env e;
#include "base_worker_wiring.inc"
    return e;
}
}  // namespace

int main() {
    int checks = 0, failures = 0;
    const auto check = [&](bool ok, const char* message) {
        ++checks;
        if (!ok) { ++failures; std::fprintf(stderr, "FAIL %s\n", message); }
    };
    for (bool base_first : {true, false}) {
        ReportWriter queue;
        worker = &queue;
        std::mutex mu;
        std::condition_variable cv;
        bool inside = false, release = false;
        queue.post([&] {
            std::unique_lock lock(mu);
            inside = true;
            cv.notify_all();
            cv.wait(lock, [&] { return release; });
        }, ReportWriter::Job::Gate);
        {
            std::unique_lock lock(mu);
            check(cv.wait_for(lock, std::chrono::seconds(5), [&] { return inside; }), "worker entered the held job");
        }
        auto env = make_env();
        std::atomic<int> base_calls{0};
        views::calls = 0;
        const auto prepare = [&] { env.post_work([&] { ++base_calls; }); };
        if (base_first) { prepare(); env.warm_views(); }
        else { env.warm_views(); prepare(); }
        {
            std::lock_guard lock(mu);
            release = true;
            cv.notify_all();
        }
        queue.wait_idle();
        check(base_calls == 1, "catalog warm did not discard the pending base preparation");
        check(views::calls == 1, "base preparation did not discard the pending catalog warm");
    }
    std::printf("registry-base-worker: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
