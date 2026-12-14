/* Read side of the /lifeline_frames ring for C and C++ readers (dsm_ai). lf_shm.h uses C11 atomics, which
 * C++17 cannot include, so readers use this opaque API instead. */
#ifndef LF_RING_H
#define LF_RING_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct lf_frame_meta {
    uint32_t frame_seq;
    uint16_t format;   /* LF_FMT_JPEG or LF_FMT_RGB24 */
    uint16_t width;
    uint16_t height;
    uint16_t reserved;
    uint32_t len;
    uint64_t arrival_ns;
    uint64_t published; /* ring counter value of this frame */
};

/* Map the ring read-only. NULL with errno set if camrx has not created it yet. */
const void *lf_ring_open(void);
void lf_ring_close(const void *ring);

/* Copy the newest frame if it is newer than *last_published. Returns 1 and updates *last_published and *m;
 * 0 if there is nothing new; -1 if no consistent copy could be made (writer overtook us) or the frame does
 * not fit in cap bytes. Frames between the previous one and the newest are skipped (Requirement 3.6). */
int lf_ring_read_latest(const void *ring, uint64_t *last_published, struct lf_frame_meta *m, uint8_t *buf,
                        size_t cap);

/* 1 while a camsend connection or replay is active. */
int lf_ring_connected(const void *ring);

#ifdef __cplusplus
}
#endif

#endif
