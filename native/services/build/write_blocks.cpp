// SPDX-License-Identifier: MIT
// gate: binder worldState (kiln.build's prepared block writer behind the terrain action)
// write_blocks (since 0.2.0-dev.32.18; managed Build.ApplyPatches and Build.StartPatchJob): whole commit blocks a caller
// prepared, in one call. Per block, in order: read it, set its cells (a cell with an expected value only while the world
// still holds that value), commit it once when a cell changed (vox_commit_block: the same store commit write uses), read
// it back. Zones and player bases are checked on every block's changed cells before anything commits; the transient
// journal is told before the commits, as write tells it; Kiln save regions are kept once for the call. kiln_build.h
// ("Prepared block writes") is the contract. Everything here runs on the tick thread.
#include <algorithm>
#include <chrono>

#include "internal.h"

namespace kb {
namespace {

constexpr size_t kBlockCells = static_cast<size_t>(kBlock) * kBlock * kBlock;
const uint32_t kBlockDims[3] = {kBlock, kBlock, kBlock};

// a multiple of the block edge (also below zero: -8 % 8 == 0 in C++)
bool on_block_grid(int32_t v) { return v % static_cast<int32_t>(kBlock) == 0; }

double ms_since(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

}  // namespace

KilnResult vox_write_blocks(const KilnBuildBlockWrite* w, KilnBuildBlockResult* result, uint32_t zone_action) {
    if (!w || w->size < sizeof(KilnBuildBlockWrite)) return KILN_ERR_INVALID_ARGUMENT;
    if (result && result->size < sizeof(KilnBuildBlockResult)) return KILN_ERR_INVALID_ARGUMENT;
    KilnBuildBlockResult r{};
    r.size = sizeof r;
    r.at = UINT32_MAX;
    auto finish = [&](KilnResult rc) {
        if (rc == KILN_OK) r.at = r.done;
        if (result) {
            const uint32_t sz = result->size;
            *result = r;
            result->size = sz;
        }
        if (rc != KILN_OK) S.refused.fetch_add(1, std::memory_order_relaxed);
        return rc;
    };

    // ---- the request ----
    const bool transient = (w->flags & KILN_BUILD_F_TRANSIENT) != 0;
    const bool game_save = (w->flags & KILN_BUILD_F_GAME_SAVE) != 0;
    const bool unloaded = (w->flags & KILN_BUILD_F_UNLOADED) != 0;
    if (w->edge != kBlock || w->reserved != 0 || (w->flags & KILN_BUILD_F_DRY_RUN) || (transient && (unloaded || game_save)))
        return finish(KILN_ERR_INVALID_ARGUMENT);
    if (w->count == 0) return finish(KILN_OK);
    if (!w->origins || !w->cells) return finish(KILN_ERR_INVALID_ARGUMENT);
    const size_t n = w->count;
    {
        std::vector<std::array<int32_t, 3>> keys(n);
        for (size_t i = 0; i < n; ++i) {
            const int32_t* o = w->origins + 3 * i;
            if (!on_block_grid(o[0]) || !on_block_grid(o[1]) || !on_block_grid(o[2]) || !box_ok(o, kBlockDims, nullptr))
                return finish(KILN_ERR_INVALID_ARGUMENT);
            keys[i] = {o[0], o[1], o[2]};
        }
        // one block given twice would be read twice before either commit, and its second commit would undo the first
        std::sort(keys.begin(), keys.end());
        if (std::adjacent_find(keys.begin(), keys.end()) != keys.end()) return finish(KILN_ERR_INVALID_ARGUMENT);
    }
    bool expects = !w->modes && w->expected;
    if (w->modes)
        for (size_t k = 0; k < n * kBlockCells; ++k) {
            if (w->modes[k] > KILN_BUILD_CELL_EXPECT) return finish(KILN_ERR_INVALID_ARGUMENT);
            expects |= w->modes[k] == KILN_BUILD_CELL_EXPECT;
        }
    if (expects && !w->expected) return finish(KILN_ERR_INVALID_ARGUMENT);
    if (!tick_thread()) return finish(KILN_ERR_WRONG_THREAD);
    if (!F.write || !regions_lifecycle_safe() || (!transient && !game_save && !F.persist)) return finish(KILN_ERR_UNAVAILABLE);
    const VoxelWorld* v = vox();
    if (!v || !world_running()) return finish(KILN_ERR_UNAVAILABLE);

    // ---- read and set, block by block, up to the first block that is not loaded ----
    std::vector<KilnVoxel> own_before;
    KilnVoxel* old = w->before;
    if (!old) {
        own_before.resize(n * kBlockCells);
        old = own_before.data();
    }
    std::vector<KilnVoxel> cur(n * kBlockCells);
    std::vector<uint8_t> addressed(n * kBlockCells, 0);  // the cells this call sets (the transient journal's input)
    std::vector<uint8_t> dirty(n, 0);
    std::vector<std::array<KilnVec3, 2>> changed(n);     // each dirty block's changed cells, metres
    std::vector<uint32_t> block_changed(n, 0), block_kept(n, 0);
    size_t ready = n;
    for (size_t i = 0; i < n; ++i) {
        const int32_t* o = w->origins + 3 * i;
        if (!unloaded && !vox_ready_box(*v, o, kBlockDims, true)) {
            ready = i;  // asked for; the blocks before it go now
            r.flags |= KILN_BUILD_R_NOT_LOADED;
            break;
        }
        KilnVoxel* ob = old + i * kBlockCells;
        const KilnResult rc = vox_read(o, kBlockDims, ob, kBlockCells);
        if (rc == KILN_ERR_UNAVAILABLE && !unloaded) {
            ready = i;
            r.flags |= KILN_BUILD_R_NOT_LOADED;
            break;
        }
        if (rc != KILN_OK && rc != KILN_ERR_UNAVAILABLE) return finish(rc);  // a read fault: nothing written
        KilnVoxel* cb = cur.data() + i * kBlockCells;
        std::memcpy(cb, ob, kBlockCells * sizeof(KilnVoxel));
        uint32_t lo[3] = {kBlock, kBlock, kBlock}, hi[3] = {0, 0, 0};
        for (uint32_t z = 0; z < kBlock; ++z)
            for (uint32_t y = 0; y < kBlock; ++y)
                for (uint32_t x = 0; x < kBlock; ++x) {
                    const size_t k = (static_cast<size_t>(z) * kBlock + y) * kBlock + x, at = i * kBlockCells + k;
                    const uint8_t mode = w->modes ? w->modes[at] : w->expected ? KILN_BUILD_CELL_EXPECT : KILN_BUILD_CELL_WRITE;
                    if (mode == KILN_BUILD_CELL_LEAVE) continue;
                    const KilnVoxel nv = w->cells[at];
                    if (mode == KILN_BUILD_CELL_EXPECT && ob[k] != w->expected[at]) {
                        if (ob[k] != nv) ++block_kept[i];  // changed since the caller read it: the later change stays
                        continue;
                    }
                    addressed[at] = 1;
                    if (ob[k] == nv) continue;
                    cb[k] = nv;
                    ++block_changed[i];
                    dirty[i] = 1;
                    lo[0] = std::min(lo[0], x), lo[1] = std::min(lo[1], y), lo[2] = std::min(lo[2], z);
                    hi[0] = std::max(hi[0], x + 1), hi[1] = std::max(hi[1], y + 1), hi[2] = std::max(hi[2], z + 1);
                }
        if (dirty[i])
            changed[i] = {KilnVec3{cell_lo(*v, 0, o[0] + static_cast<int32_t>(lo[0])), cell_lo(*v, 1, o[1] + static_cast<int32_t>(lo[1])),
                                   cell_lo(*v, 2, o[2] + static_cast<int32_t>(lo[2]))},
                          KilnVec3{cell_lo(*v, 0, o[0] + static_cast<int32_t>(hi[0])), cell_lo(*v, 1, o[1] + static_cast<int32_t>(hi[1])),
                                   cell_lo(*v, 2, o[2] + static_cast<int32_t>(hi[2]))}};
    }

    // ---- policy, on the changed cells of every block, before anything commits (a refusal writes nothing) ----
    std::vector<size_t> to_commit;
    std::vector<std::array<KilnVec3, 2>> boxes;
    for (size_t i = 0; i < ready; ++i)
        if (dirty[i]) to_commit.push_back(i), boxes.push_back(changed[i]);
    if ((w->flags & KILN_BUILD_F_RESPECT_ZONES) && !to_commit.empty())
        for (size_t j = 0; j < to_commit.size(); ++j)
            if (const uint32_t zone = zone_denies_box(w->actor, boxes[j][0], boxes[j][1], zone_action)) {
                r.flags = KILN_BUILD_R_ZONE;
                r.zone = zone;
                r.at = static_cast<uint32_t>(to_commit[j]);
                return finish(KILN_ERR_REVOKED);
            }
    if (!(w->flags & KILN_BUILD_F_IN_BASES) && !to_commit.empty()) {
        KilnEntity altar = 0;
        const size_t j = first_touching_base(boxes, &altar);
        if (j < boxes.size()) {
            r.flags = KILN_BUILD_R_BASE;
            r.zone = altar;
            r.at = static_cast<uint32_t>(to_commit[j]);
            return finish(KILN_ERR_REVOKED);
        }
    }

    // ---- the transient journal, on disk BEFORE the commits, or no commit (as write) ----
    std::vector<std::array<int32_t, 3>> origins(ready);
    for (size_t i = 0; i < ready; ++i) origins[i] = {w->origins[3 * i], w->origins[3 * i + 1], w->origins[3 * i + 2]};
    if (ready > 0) {
        const KilnResult rc = transient ? transient_note_before_blocks(origins, old, cur.data(), addressed.data())
                                        : transient_kept_before_blocks(origins, addressed.data());
        if (rc != KILN_OK) {
            r.flags = 0;
            return finish(rc);
        }
    }

    // ---- commit each changed block once ----
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<std::array<int32_t, 3>> committed;
    committed.reserve(to_commit.size());
    size_t faulted = SIZE_MAX;
    for (size_t i : to_commit) {
        if (!vox_commit_block(*v, w->origins + 3 * i, cur.data() + i * kBlockCells)) {
            KB_E("write_blocks: the voxel writer faulted at block %d,%d,%d after %zu block(s); voxel writes are off",
                 w->origins[3 * i], w->origins[3 * i + 1], w->origins[3 * i + 2], committed.size());
            faulted = i;
            break;
        }
        committed.push_back(origins[i]);
    }
    r.milliseconds = ms_since(t0);
    r.blocks_written = static_cast<uint32_t>(committed.size());
    if (faulted != SIZE_MAX && !transient) {
        // the changed blocks not committed still hold their transient cells: their records come back (as write)
        std::vector<std::array<int32_t, 3>> rest;
        for (size_t i : to_commit)
            if (i >= faulted) rest.push_back(origins[i]);
        transient_kept_failed(rest);
    }
    const size_t done = faulted == SIZE_MAX ? ready : faulted;
    if (!committed.empty()) {
        r.flags |= KILN_BUILD_R_CHANGED;
        if (!transient && !game_save) {
            regions_keep_blocks(committed, kBlock);  // once for the call
            r.flags |= KILN_BUILD_R_KEPT;
        }
    }

    // ---- read back ----
    bool verified = true;
    std::vector<KilnVoxel> back(kBlockCells);
    for (size_t i = 0; i < done; ++i) {
        KilnVoxel* after = w->after ? w->after + i * kBlockCells : nullptr;
        if (!dirty[i]) {
            if (after) std::memcpy(after, old + i * kBlockCells, kBlockCells * sizeof(KilnVoxel));
            continue;
        }
        KilnVoxel* into = after ? after : back.data();
        const bool read = vox_read(w->origins + 3 * i, kBlockDims, into, kBlockCells) != KILN_ERR_INTERNAL;
        if (!read || std::memcmp(into, cur.data() + i * kBlockCells, kBlockCells * sizeof(KilnVoxel)) != 0) {
            verified = false;
            KB_W("write_blocks: block %d,%d,%d did not read back as written", w->origins[3 * i], w->origins[3 * i + 1],
                 w->origins[3 * i + 2]);
            // the read-back faulted: report what the call set, the best knowledge there is
            if (!read && after) std::memcpy(after, cur.data() + i * kBlockCells, kBlockCells * sizeof(KilnVoxel));
        }
    }
    if (verified) r.flags |= KILN_BUILD_R_VERIFIED;
    r.done = static_cast<uint32_t>(done);
    // the cells of the blocks done (a faulted block's are not counted, as write does not count a faulted write's)
    for (size_t i = 0; i < done; ++i) r.cells_changed += block_changed[i], r.cells_kept += block_kept[i];
    if (!committed.empty()) {
        S.writes.fetch_add(1, std::memory_order_relaxed);
        S.cells_written.fetch_add(r.cells_changed, std::memory_order_relaxed);
        S.blocks_written.fetch_add(committed.size(), std::memory_order_relaxed);
    }
    if (faulted != SIZE_MAX) {
        r.at = static_cast<uint32_t>(faulted);
        return finish(KILN_ERR_INTERNAL);
    }
    return finish(KILN_OK);
}

}  // namespace kb
