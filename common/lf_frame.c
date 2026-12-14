#include "lf_frame.h"

/* Returns 1 complete, 0 EOF before any byte, -2 EOF after some bytes, -1 error. */
static int read_full(lf_read_fn rd, void *ctx, void *buf, size_t n)
{
    uint8_t *p = buf;
    size_t got = 0;
    while (got < n) {
        long r = rd(ctx, p + got, n - got);
        if (r < 0) return -1;
        if (r == 0) return got ? -2 : 0;
        got += (size_t)r;
    }
    return 1;
}

enum lf_frame_status lf_frame_validate(const struct lf_frame_hdr *h)
{
    if (h->magic != LF_FRAME_MAGIC) return LF_FR_BAD_MAGIC;
    if (h->version != LF_FRAME_VERSION) return LF_FR_BAD_VERSION;
    if (h->format == LF_FMT_ECHO) return h->payload_len == 0 ? LF_FR_ECHO : LF_FR_BAD_LENGTH;
    if (h->format != LF_FMT_JPEG && h->format != LF_FMT_RGB24) return LF_FR_BAD_FORMAT;
    if (h->width == 0 || h->height == 0 || h->width > LF_FRAME_MAX_W || h->height > LF_FRAME_MAX_H)
        return LF_FR_BAD_SIZE;
    uint32_t raw = (uint32_t)h->width * h->height * 3u;
    if (h->format == LF_FMT_RGB24) return h->payload_len == raw ? LF_FR_OK : LF_FR_BAD_LENGTH;
    return (h->payload_len > 0 && h->payload_len <= raw) ? LF_FR_OK : LF_FR_BAD_LENGTH;
}

enum lf_frame_status lf_frame_read(lf_read_fn rd, void *ctx, struct lf_frame_hdr *h, uint8_t *payload, size_t cap)
{
    int r = read_full(rd, ctx, h, sizeof *h);
    if (r == 0) return LF_FR_EOF;
    if (r == -2) return LF_FR_TRUNCATED;
    if (r < 0) return LF_FR_IO_ERROR;
    enum lf_frame_status s = lf_frame_validate(h);
    if (s != LF_FR_OK) return s;
    if (h->payload_len > cap) return LF_FR_BAD_LENGTH;
    r = read_full(rd, ctx, payload, h->payload_len);
    if (r == 1) return LF_FR_OK;
    return r == -1 ? LF_FR_IO_ERROR : LF_FR_TRUNCATED; /* 0 or -2: the stream ended inside the frame */
}

const char *lf_frame_status_str(enum lf_frame_status s)
{
    switch (s) {
    case LF_FR_OK: return "ok";
    case LF_FR_ECHO: return "echo";
    case LF_FR_EOF: return "end of stream";
    case LF_FR_TRUNCATED: return "truncated";
    case LF_FR_IO_ERROR: return "I/O error";
    case LF_FR_BAD_MAGIC: return "bad magic";
    case LF_FR_BAD_VERSION: return "bad version";
    case LF_FR_BAD_FORMAT: return "bad format";
    case LF_FR_BAD_SIZE: return "bad size";
    case LF_FR_BAD_LENGTH: return "bad payload length";
    }
    return "unknown";
}
