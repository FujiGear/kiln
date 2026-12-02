/* SPDX-License-Identifier: MIT
 * Kiln-internal (NOT core/abi, NOT kiln-abi, NOT the SDK): checked with its layout_size, never an ABI promise.
 *
 * kiln.internal.saves.io v1 (saves-io, the patch after 0.2.0-dev.32.11): how Kiln.Saves' writer reached the disk, for the
 * "saves" section of the server world's tick-stats.jsonl (io_stats.h), so a slow disk shows there plainly. kiln.saves owns
 * it and hands it to Kiln.Saves through its gate_table member (kiln_saves.h) by this name; nobody publishes it.
 *  - report(sample): one job of the writer is done (a staging, a confirmation, a character sidecar file). Any thread;
 *    copies the sample and returns. KILN_ERR_INVALID_ARGUMENT for a sample whose size is below this layout's.
 */
#pragma once
#include <cstddef>
#include <cstdint>

#include "kiln_api.h"

#define KILN_SAVES_IO_INTERNAL_SERVICE "kiln.internal.saves.io"
#define KILN_SAVES_IO_INTERNAL_VERSION 1u

extern "C" {

enum {
    KILN_SAVES_IO_STAGING = 1,      /* a save's staging: blobs and the pending manifest */
    KILN_SAVES_IO_CONFIRMATION = 2, /* a save's confirmation (and its pruning) */
    KILN_SAVES_IO_SIDECAR = 3,      /* a hosted player's character sidecar */
};

enum {
    KILN_SAVES_IO_INLINE = 1, /* written on the calling thread (no writer task could run) */
    KILN_SAVES_IO_FAILED = 2, /* its tries failed (logged by Kiln.Saves) */
};

typedef struct KilnSavesIoSample {
    uint32_t size; /* sizeof(KilnSavesIoSample) */
    uint32_t kind; /* KILN_SAVES_IO_* */
    uint32_t flags;
    uint32_t files;   /* files written */
    uint32_t forced;  /* of them forced to disk (FlushFileBuffers) */
    uint32_t through; /* of them written through (FILE_FLAG_WRITE_THROUGH) */
    double queued_ms; /* waited in the writer's queue (a staging: also its hold) */
    double work_ms;   /* its file work */
    double worst_ms;  /* its slowest file operation */
    char worst[48];   /* which ("renaming", "forcing to disk", ...), NUL-terminated ASCII */
} KilnSavesIoSample;

typedef struct KilnSavesIoInternalApi {
    KilnServiceHeader header; /* { sizeof(KilnSavesIoInternalApi), KILN_SAVES_IO_INTERNAL_VERSION } */
    uint32_t layout_size;     /* sizeof(KilnSavesIoInternalApi) of the build that made it */
    uint32_t reserved;
    KilnResult(KILN_CALL* report)(const KilnSavesIoSample* sample);
} KilnSavesIoInternalApi;

}  // extern "C"

static_assert(sizeof(KilnSavesIoSample) == 96 && offsetof(KilnSavesIoSample, queued_ms) == 24 &&
                  offsetof(KilnSavesIoSample, worst) == 48,
              "kiln.internal.saves.io v1 sample (Kiln.Saves IoStatsNative.cs mirrors it)");
static_assert(sizeof(KilnSavesIoInternalApi) == 24 && offsetof(KilnSavesIoInternalApi, report) == 16,
              "kiln.internal.saves.io v1 (Kiln-internal; checked with layout_size, not an ABI promise)");
