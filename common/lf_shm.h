/* Shared-memory regions and the sequence lock that protects them (design.md, "Shared memory").
 * One writer per region; readers never block the writer. A reader copies the data and retries if the
 * sequence number was odd (write in progress) or changed during the copy.
 */
#ifndef LF_SHM_H
#define LF_SHM_H

#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>

#include "lf_msg.h"


#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    _Atomic uint32_t seq; /* odd while a write is in progress */
    uint32_t reserved;
} lf_seqlock;

/* Writer side. Must be paired; only one writer per lock. */
void lf_seq_write_begin(lf_seqlock *l);
void lf_seq_write_end(lf_seqlock *l);

/* Copies n bytes from src (protected by l) to dst. Returns 0 on a consistent copy, -1 if no consistent
 * copy was obtained in max_tries attempts (writer stuck mid-write or writing faster than we copy). */
int lf_seq_read(const lf_seqlock *l, void *dst, const void *src, size_t n, unsigned max_tries);

/* Current sequence value (even when stable); lets readers detect "nothing new" cheaply. */
uint32_t lf_seq_peek(const lf_seqlock *l);

/* ---------------------------------------------------------------- regions */
#define LF_SHM_MAGIC 0x4D48534Cu /* 'LSHM' */
#define LF_SHM_VERSION 1u

#define LF_SHM_FRAMES "/lifeline_frames"
#define LF_SHM_VEHICLE "/lifeline_vehicle"
#define LF_SHM_VCTL "/lifeline_vctl"

#define LF_FRAME_SLOTS 4u

struct lf_frame_slot {
    lf_seqlock lock;
    uint32_t frame_seq;
    uint16_t format;  /* LF_FMT_JPEG or LF_FMT_RGB24 */
    uint16_t width;
    uint16_t height;
    uint16_t reserved;
    uint32_t len;
    uint64_t arrival_ns; /* camrx CLOCK_MONOTONIC arrival time */
    uint8_t payload[LF_FRAME_MAX_PAYLOAD];
};

struct lf_shm_frames {
    uint32_t magic;
    uint32_t version;
    _Atomic uint32_t latest;     /* slot index of the newest complete frame */
    _Atomic uint32_t connected;  /* 1 while a camsend connection (or replay) is active */
    _Atomic uint64_t published;  /* frames published since the region was created */
    _Atomic uint64_t last_arrival_ns;
    /* receive statistics, updated once per second by camrx (Requirement 1.3) */
    _Atomic uint32_t fps_x100;
    _Atomic uint32_t max_gap_ms;     /* largest inter-arrival gap in the last second */
    _Atomic uint32_t rx_errors;      /* invalid headers and truncated frames since start */
    _Atomic uint32_t connections;    /* accepted connections since start */
    struct lf_frame_slot slot[LF_FRAME_SLOTS];
};

struct lf_shm_vehicle {
    uint32_t magic;
    uint32_t version;
    lf_seqlock lock;
    struct lf_vehicle_state st;
};

/* Release-lateness histogram of the vctl loop: 0.1 ms bins up to 20 ms, last bin = 20 ms or more. */
#define LF_LAT_BINS 201u
#define LF_LAT_BIN_NS 100000u
#define LF_LAT_RECENT 256u

struct lf_shm_vctl {
    uint32_t magic;
    uint32_t version;
    lf_seqlock lock;
    struct lf_vctl_status st;
    /* Written by vctl outside the sequence lock (single writer, monotonic counters; readers tolerate a
     * cycle of skew). */
    _Atomic uint64_t hist_total;
    _Atomic uint32_t hist[LF_LAT_BINS];
    _Atomic uint32_t recent_us[LF_LAT_RECENT]; /* lateness of the last cycles, index = cycle % 256 */
};

/* Per-process identity, one region per process ("/lifeline_proc_<name>"), written by the process itself at
 * start (lf_proc_announce in lf_ipc.c). Non-root readers cannot inspect other user IDs' processes in /proc,
 * so the read-only dashboard learns pid, user ID and scheduling from here; a restart by SLM rewrites it. */
#define LF_SHM_PROC_PREFIX "/lifeline_proc_"

struct lf_proc_info {
    int32_t pid;
    uint32_t uid;
    uint32_t gid;
    int32_t policy;      /* SCHED_FIFO, SCHED_RR, SCHED_SPORADIC, ... of the main thread */
    int32_t prio;        /* main-thread priority (sporadic: the high priority) */
    int32_t low_prio;    /* SCHED_SPORADIC low priority, else -1 */
    uint32_t budget_us;  /* SCHED_SPORADIC initial budget, else 0 */
    uint32_t period_us;  /* SCHED_SPORADIC replenishment period, else 0 */
    uint64_t start_ns;   /* CLOCK_MONOTONIC when announced */
    char name[16];
};

struct lf_shm_proc {
    uint32_t magic;
    uint32_t version;
    lf_seqlock lock;
    struct lf_proc_info st;
};

/* Create (or reopen after a restart) a region for writing; sets magic and version. Mode 0644 so that
 * readers running under other user IDs can map it read-only. Returns 0 or -1 with errno set. */
int lf_shm_create(const char *name, size_t size, void **out);

/* Map an existing region read-only; checks its size, magic and version. Returns 0 or -1 with errno set
 * (ENOENT if the writer has not created it yet, EPROTO on a magic or version mismatch). */
int lf_shm_open_ro(const char *name, size_t size, const void **out);

void lf_shm_unmap(const void *p, size_t size);

#ifdef __cplusplus
}
#endif

#endif
