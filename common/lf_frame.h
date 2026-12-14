/* Camera frame stream reading and validation (Requirement 1.2). Pure C, no QNX calls, so it is unit-tested
 * with an in-memory reader (tests/test_frame.c). */
#ifndef LF_FRAME_H
#define LF_FRAME_H

#include <stddef.h>
#include <stdint.h>

#include "lf_msg.h"


#ifdef __cplusplus
extern "C" {
#endif
enum lf_frame_status {
    LF_FR_OK = 0,
    LF_FR_ECHO,           /* echo message (no payload): reply with the header */
    LF_FR_EOF,            /* clean end of stream between messages */
    LF_FR_TRUNCATED,      /* stream ended inside a header or payload */
    LF_FR_IO_ERROR,       /* reader returned an error */
    LF_FR_BAD_MAGIC,      /* from here on: header invalid, stream cannot be resynchronised */
    LF_FR_BAD_VERSION,
    LF_FR_BAD_FORMAT,
    LF_FR_BAD_SIZE,       /* width/height 0 or above 1280x720 */
    LF_FR_BAD_LENGTH,     /* payload length inconsistent with format and size */
};

/* Reads up to n bytes; returns bytes read (> 0), 0 at end of stream, -1 on error. */
typedef long (*lf_read_fn)(void *ctx, void *buf, size_t n);

/* Header check only. */
enum lf_frame_status lf_frame_validate(const struct lf_frame_hdr *h);

/* Read one message: header into *h and, for frames, payload_len bytes into payload (capacity cap, which
 * must be at least LF_FRAME_MAX_PAYLOAD for full coverage; a smaller cap yields LF_FR_BAD_LENGTH).
 * For any status >= LF_FR_BAD_MAGIC the caller must close the stream. */
enum lf_frame_status lf_frame_read(lf_read_fn rd, void *ctx, struct lf_frame_hdr *h, uint8_t *payload, size_t cap);

const char *lf_frame_status_str(enum lf_frame_status s);

#ifdef __cplusplus
}
#endif

#endif
