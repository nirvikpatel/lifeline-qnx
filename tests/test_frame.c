/* Frame header validation and stream reading (Task 3.4, Requirement 1.2). */
#include <stdint.h>
#include <string.h>

#include "lf_frame.h"
#include "lf_test.h"

/* In-memory stream; `chunk` limits bytes per read to exercise partial reads. */
struct mem {
    const uint8_t *p;
    size_t len, pos, chunk;
    int fail_at; /* return -1 once pos reaches this (or -1 = never) */
};

static long mem_read(void *ctx, void *buf, size_t n)
{
    struct mem *m = ctx;
    if (m->fail_at >= 0 && m->pos >= (size_t)m->fail_at) return -1;
    size_t left = m->len - m->pos;
    if (n > left) n = left;
    if (m->chunk && n > m->chunk) n = m->chunk;
    memcpy(buf, m->p + m->pos, n);
    m->pos += n;
    return (long)n;
}

static uint8_t g_stream[2 * (32 + 640 * 480 * 3)];
static uint8_t g_payload[LF_FRAME_MAX_PAYLOAD];

static struct lf_frame_hdr hdr(uint16_t fmt, uint16_t w, uint16_t h, uint32_t len, uint32_t seq)
{
    struct lf_frame_hdr x;
    memset(&x, 0, sizeof x);
    x.magic = LF_FRAME_MAGIC;
    x.version = LF_FRAME_VERSION;
    x.format = fmt;
    x.width = w;
    x.height = h;
    x.payload_len = len;
    x.seq = seq;
    return x;
}

static size_t put(size_t at, const struct lf_frame_hdr *h, size_t payload_bytes)
{
    memcpy(g_stream + at, h, sizeof *h);
    for (size_t i = 0; i < payload_bytes; i++) g_stream[at + sizeof *h + i] = (uint8_t)(i * 7u);
    return at + sizeof *h + payload_bytes;
}

static enum lf_frame_status read1(size_t len, size_t chunk, struct lf_frame_hdr *out)
{
    struct mem m = { g_stream, len, 0, chunk, -1 };
    return lf_frame_read(mem_read, &m, out, g_payload, sizeof g_payload);
}

static void test_valid_rgb24_and_jpeg(void)
{
    struct lf_frame_hdr h = hdr(LF_FMT_RGB24, 640, 480, 640 * 480 * 3, 5), out;
    size_t n = put(0, &h, h.payload_len);
    CHECK_INT(read1(n, 1500, &out), LF_FR_OK); /* partial reads of 1500 bytes, like TCP segments */
    CHECK_INT(out.seq, 5);
    CHECK_INT(g_payload[1], 7);
    CHECK_INT(g_payload[h.payload_len - 1], (uint8_t)((h.payload_len - 1) * 7u));

    h = hdr(LF_FMT_JPEG, 640, 480, 52000, 6);
    n = put(0, &h, h.payload_len);
    CHECK_INT(read1(n, 0, &out), LF_FR_OK);
    CHECK_INT(out.payload_len, 52000);

    h = hdr(LF_FMT_RGB24, 1280, 720, 1280 * 720 * 3, 7); /* the maximum */
    CHECK_INT(lf_frame_validate(&h), LF_FR_OK);
}

static void test_two_frames_then_eof(void)
{
    struct lf_frame_hdr a = hdr(LF_FMT_JPEG, 640, 480, 1000, 1), b = hdr(LF_FMT_JPEG, 640, 480, 2000, 2), out;
    size_t n = put(0, &a, 1000);
    n = put(n, &b, 2000);
    struct mem m = { g_stream, n, 0, 0, -1 };
    CHECK_INT(lf_frame_read(mem_read, &m, &out, g_payload, sizeof g_payload), LF_FR_OK);
    CHECK_INT(out.seq, 1);
    CHECK_INT(lf_frame_read(mem_read, &m, &out, g_payload, sizeof g_payload), LF_FR_OK);
    CHECK_INT(out.seq, 2);
    CHECK_INT(lf_frame_read(mem_read, &m, &out, g_payload, sizeof g_payload), LF_FR_EOF);
}

static void test_echo(void)
{
    struct lf_frame_hdr h = hdr(LF_FMT_ECHO, 0, 0, 0, 9), out;
    size_t n = put(0, &h, 0);
    CHECK_INT(read1(n, 0, &out), LF_FR_ECHO);
    CHECK_INT(out.seq, 9);
    h.payload_len = 4; /* echo must not carry a payload */
    CHECK_INT(lf_frame_validate(&h), LF_FR_BAD_LENGTH);
}

static void test_truncated(void)
{
    struct lf_frame_hdr h = hdr(LF_FMT_JPEG, 640, 480, 5000, 1), out;
    put(0, &h, 5000);
    CHECK_INT(read1(10, 0, &out), LF_FR_TRUNCATED);          /* inside the header */
    CHECK_INT(read1(32 + 4999, 0, &out), LF_FR_TRUNCATED);   /* one byte short of the payload */
    CHECK_INT(read1(0, 0, &out), LF_FR_EOF);
}

static void test_io_error(void)
{
    struct lf_frame_hdr h = hdr(LF_FMT_JPEG, 640, 480, 5000, 1), out;
    size_t n = put(0, &h, 5000);
    struct mem m = { g_stream, n, 0, 50, 100 }; /* 50-byte reads, so a read starts at or after byte 100 */
    CHECK_INT(lf_frame_read(mem_read, &m, &out, g_payload, sizeof g_payload), LF_FR_IO_ERROR);
}

static void test_oversized(void)
{
    struct lf_frame_hdr h = hdr(LF_FMT_RGB24, 1281, 720, 1281u * 720u * 3u, 1);
    CHECK_INT(lf_frame_validate(&h), LF_FR_BAD_SIZE);
    h = hdr(LF_FMT_RGB24, 1280, 721, 1280u * 721u * 3u, 1);
    CHECK_INT(lf_frame_validate(&h), LF_FR_BAD_SIZE);
    h = hdr(LF_FMT_JPEG, 0, 480, 100, 1);
    CHECK_INT(lf_frame_validate(&h), LF_FR_BAD_SIZE);
    /* A payload bigger than the caller's buffer is refused before reading it. */
    h = hdr(LF_FMT_JPEG, 640, 480, 50000, 1);
    struct lf_frame_hdr out;
    size_t n = put(0, &h, 50000);
    struct mem m = { g_stream, n, 0, 0, -1 };
    CHECK_INT(lf_frame_read(mem_read, &m, &out, g_payload, 1000), LF_FR_BAD_LENGTH);
}

static void test_wrong_format_magic_version(void)
{
    struct lf_frame_hdr h = hdr(3, 640, 480, 1000, 1);
    CHECK_INT(lf_frame_validate(&h), LF_FR_BAD_FORMAT);
    h = hdr(LF_FMT_JPEG, 640, 480, 1000, 1);
    h.magic = 0x12345678;
    CHECK_INT(lf_frame_validate(&h), LF_FR_BAD_MAGIC);
    h = hdr(LF_FMT_JPEG, 640, 480, 1000, 1);
    h.version = 2;
    CHECK_INT(lf_frame_validate(&h), LF_FR_BAD_VERSION);
}

static void test_length_mismatch(void)
{
    struct lf_frame_hdr h = hdr(LF_FMT_RGB24, 640, 480, 640 * 480 * 3 - 1, 1);
    CHECK_INT(lf_frame_validate(&h), LF_FR_BAD_LENGTH);
    h = hdr(LF_FMT_RGB24, 640, 480, 640 * 480 * 3 + 1, 1);
    CHECK_INT(lf_frame_validate(&h), LF_FR_BAD_LENGTH);
    h = hdr(LF_FMT_JPEG, 640, 480, 640 * 480 * 3 + 1, 1); /* JPEG larger than raw */
    CHECK_INT(lf_frame_validate(&h), LF_FR_BAD_LENGTH);
    h = hdr(LF_FMT_JPEG, 640, 480, 0, 1);
    CHECK_INT(lf_frame_validate(&h), LF_FR_BAD_LENGTH);
}

int main(void)
{
    RUN(test_valid_rgb24_and_jpeg);
    RUN(test_two_frames_then_eof);
    RUN(test_echo);
    RUN(test_truncated);
    RUN(test_io_error);
    RUN(test_oversized);
    RUN(test_wrong_format_magic_version);
    RUN(test_length_mismatch);
    TEST_DONE("test_frame");
}
