// SPDX-License-Identifier: MIT
// The production revision combiner (extracted by export_revision_test.sh), over controlled native input marks.
#include <array>
#include <atomic>
#include <cstdio>
#include <stdexcept>
#include <thread>
#include "../content.h"

namespace kc {
StoreMutex test_mu;
void StoreMutex::lock() { m_.lock(); }
void StoreMutex::unlock() { m_.unlock(); }
bool StoreMutex::try_lock() { return m_.try_lock(); }
StoreMutex& store_mutex() { return test_mu; }
std::array<uint64_t, 5> marks{};
uint64_t store_value_revision() { return marks[0]; }
uint64_t nc_export_fingerprint() { return marks[1]; }
uint64_t nc_export_changes() { return marks[2]; }
namespace gd {
uint64_t clones_export_fingerprint() { return marks[3]; }
uint64_t clones_export_changes() { return marks[4]; }
}
#include "export_revision.inc"
}

int main() {
    using namespace kc;
    int checks = 0;
    auto check = [&](bool ok, const char* text) { if (!ok) throw std::runtime_error(text); ++checks; };
    try {
        auto revision = content_export_revision();
        check(content_export_revision() == revision, "unchanged inputs must not move the revision");
        ++marks[0];
        check(content_export_revision() != revision, "a store batch must move it");
        revision = content_export_revision();
        ++marks[1];
        check(content_export_revision() != revision, "a definition fingerprint must move it");
        revision = content_export_revision();
        // A -> B -> A while managed code copies B: the fingerprint is back where it began, but progress must stay dirty.
        const auto body = marks[1]; marks[1] = body + 1; ++marks[2]; marks[1] = body; ++marks[2];
        check(content_export_revision() != revision, "a definition ABA must remain visible");
        revision = content_export_revision();
        ++marks[4]; ++marks[4];
        check(content_export_revision() != revision, "a clone ABA must remain visible");
        revision = content_export_revision();
        check(content_export_revision() == revision, "a read alone must not move it");
        marks[0] = UINT64_MAX; content_export_revision();
        marks[0] = 0;
        revision = content_export_revision();
        check(content_export_revision() == revision, "zero is a valid wrapped input mark");
        std::atomic<bool> ordered{true};
        auto read = [&] {
            auto previous = content_export_revision();
            for (int i = 0; i < 5000; ++i) {
                const auto next = content_export_revision();
                if (next < previous) ordered.store(false);
                previous = next;
            }
        };
        std::thread a(read), b(read), writer([] {
            for (int i = 0; i < 5000; ++i) { std::lock_guard lock(store_mutex()); ++marks[0]; }
        });
        a.join(); b.join(); writer.join();
        check(ordered.load(), "concurrent revision samples must serialize under the store lock");
        std::printf("export-revision-test: %d checks passed\n", checks);
        return 0;
    } catch (const std::exception& error) {
        std::printf("export-revision-test: FAIL %s (%d checks passed)\n", error.what(), checks);
        return 1;
    }
}
