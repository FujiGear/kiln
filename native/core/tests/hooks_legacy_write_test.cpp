// SPDX-License-Identifier: MIT
#include "../src/services/gate_host.h"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <new>
#include <mutex>
#include <thread>

// Only fail payload-sized allocations on the current thread, so the fixture itself stays available.
thread_local size_t reject_at = SIZE_MAX;
void* operator new(size_t n) {
    if (n < reject_at) {
        if (void* p = std::malloc(n ? n : 1)) return p;
    }
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, size_t) noexcept { std::free(p); }

namespace {
struct Caller { std::atomic<uint64_t> unrecorded{0}; };
char cell = 0;
const auto address = reinterpret_cast<uintptr_t>(&cell);
std::array<kiln::gate::RawNote, 2> notes;
size_t count = 0;
std::mutex memory, schedule;
std::condition_variable change;
bool first_paused = false, second_started = false, second_done = false;
enum class Pause { None, Before, Note };
thread_local Pause pause_at = Pause::None;
bool refuse_note = false;

void pause_if(Pause point) {
    if (pause_at != point) return;
    std::unique_lock lock(schedule);
    first_paused = true;
    change.notify_all();
    change.wait(lock, [] { return second_started; });
    // A serialized second writer can only finish after we resume the first one.
    change.wait_for(lock, std::chrono::milliseconds(200), [] { return second_done; });
}

bool copy_bytes(void* dst, uintptr_t src, size_t n) {
    {
        std::lock_guard lock(memory);
        std::memcpy(dst, reinterpret_cast<const void*>(src), n);
    }
    if (src == address) pause_if(Pause::Before);
    return true;
}
struct CodeLock {
    std::mutex mutex;
    auto lock() { return std::unique_lock(mutex); }
    void touch_locked() {}
};
namespace code { CodeLock& registry() { static CodeLock lock; return lock; } }
constexpr KilnOwner kNoOwner = ~KilnOwner{0};
bool protected_refusal(const char*, KilnOwner, uintptr_t, size_t) { return false; }
bool poke(uintptr_t addr, const void* src, size_t n) {
    std::lock_guard lock(memory);
    std::memcpy(reinterpret_cast<void*>(addr), src, n);
    return true;
}
void log_failure(const char*, ...) { if (reject_at != SIZE_MAX) throw std::bad_alloc(); }
#define KLOG_E(...) log_failure(__VA_ARGS__)
#include "guarded.inc"
#include "write_decl.inc"
#include "write_bytes.inc"
}  // namespace

KilnResult kiln::gate::note_raw(KilnOwner, const RawNote& note) {
    if (refuse_note) throw std::bad_alloc();
    pause_if(Pause::Note);
    std::lock_guard lock(memory);
    notes.at(count++) = note;
    return KILN_OK;
}

namespace {
namespace gate = kiln::gate;
#include "write_now.inc"

Caller dispatch_caller;
struct NativeTier {
    KilnResult write(const void*, KilnOwner owner, uintptr_t addr, const void* src, size_t n) const {
        return write_now(dispatch_caller, owner ? owner : 1, addr, src, n, owner, KILN_GATE_REMOVAL_REVERT, "test");
    }
};
const NativeTier* tier() { static NativeTier t; return &t; }
#define KILN_HOOKS_CALLER() nullptr
#include "dispatch.inc"

bool allocation_failures() {
    std::array<char, 4097> from{}, to{};
    from.fill('a');
    const auto dest = reinterpret_cast<uintptr_t>(to.data());
    bool ok = true;
    const auto call = [&](bool owned, size_t size, KilnResult expected) {
        try {
            const auto rc = owned ? h_write_owned(2, dest, from.data(), size) : h_write(dest, from.data(), size);
            if (rc == expected) return;
            std::fprintf(stderr, "write(%zu) returned %d, expected %d\n", size, rc, expected);
        } catch (const std::bad_alloc&) {
            std::fprintf(stderr, "bad_alloc escaped %s(%zu)\n", owned ? "write_owned" : "write", size);
        }
        ok = false;
    };
    // A journal-buffer allocation fails before a write, including when logging the error also throws.
    reject_at = 64;
    call(false, 128, KILN_ERR_INTERNAL);
    call(true, 128, KILN_ERR_INTERNAL);
    ok &= to.front() == 0;
    // Writes above the Gate limit have no journal buffers. Old-size writes still land.
    call(false, from.size(), KILN_OK);
    ok &= from == to;
    reject_at = SIZE_MAX;
    // Once bytes have landed, failure in the accounting queue keeps the successful legacy result.
    to.front() = 0;
    refuse_note = true;
    call(true, 1, KILN_OK);
    refuse_note = false;
    return ok && to.front() == 'a' && dispatch_caller.unrecorded == 2;
}

bool concurrent_writes(Pause point) {
    first_paused = second_started = second_done = false;
    count = 0;
    cell = 0;
    Caller caller;
    auto write = [&](char value) {
        return write_now(caller, value, address, &value, 1, value, KILN_GATE_REMOVAL_REVERT, "test");
    };
    KilnResult a, b;
    std::thread first([&] { pause_at = point; a = write(1); });
    {
        std::unique_lock lock(schedule);
        change.wait(lock, [] { return first_paused; });
        second_started = true;
        change.notify_all();
    }
    b = write(2);
    {
        std::lock_guard lock(schedule);
        second_done = true;
        change.notify_all();
    }
    first.join();
    if (a != KILN_OK || b != KILN_OK || count != 2) return false;
    if (notes[1].after[0] != cell || notes[1].before != notes[0].after || notes[0].before[0] != 0) {
        std::fprintf(stderr, "removing the last writer would restore %d, earlier writer left %d (live %d)\n",
                     notes[1].before[0], notes[0].after[0], cell);
        return false;
    }
    return true;
}
}  // namespace

int main() {
    const bool captured = concurrent_writes(Pause::Before);
    const bool recorded = concurrent_writes(Pause::Note);
    const bool allocation = allocation_failures();
    if (!captured || !recorded || !allocation) return 1;
    std::puts("legacy write ordering and allocation failure checks passed");
}
