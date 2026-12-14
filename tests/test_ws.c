/* WebSocket handshake helpers (bridge). */
#include <string.h>

#include "../bridge/ws.h"
#include "lf_test.h"

static void hex(const uint8_t *d, char *out)
{
    for (int i = 0; i < 20; i++) {
        static const char x[] = "0123456789abcdef";
        out[2 * i] = x[d[i] >> 4];
        out[2 * i + 1] = x[d[i] & 15];
    }
    out[40] = '\0';
}

static void test_sha1_vectors(void)
{
    uint8_t d[20];
    char h[41];
    lf_sha1("abc", 3, d);
    hex(d, h);
    CHECK(strcmp(h, "a9993e364706816aba3e25717850c26c9cd0d89d") == 0);
    lf_sha1("", 0, d);
    hex(d, h);
    CHECK(strcmp(h, "da39a3ee5e6b4b0d3255bfef95601890afd80709") == 0);
    const char *m = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"; /* 56 bytes: two padding blocks */
    lf_sha1(m, strlen(m), d);
    hex(d, h);
    CHECK(strcmp(h, "84983e441c3bd26ebaae4aa1f95129e5e54670f1") == 0);
}

static void test_base64(void)
{
    char out[16];
    CHECK_INT(lf_base64((const uint8_t *)"Man", 3, out), 4);
    CHECK(strcmp(out, "TWFu") == 0);
    lf_base64((const uint8_t *)"Ma", 2, out);
    CHECK(strcmp(out, "TWE=") == 0);
    lf_base64((const uint8_t *)"M", 1, out);
    CHECK(strcmp(out, "TQ==") == 0);
}

static void test_rfc6455_accept(void)
{
    char a[29];
    lf_ws_accept("dGhlIHNhbXBsZSBub25jZQ==", a); /* RFC 6455 section 1.3 example */
    CHECK(strcmp(a, "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") == 0);
    printf("  accept = %s\n", a);
}

static void test_frame_header(void)
{
    uint8_t h[10];
    CHECK_INT(lf_ws_text_header(5, h), 2);
    CHECK_INT(h[0], 0x81);
    CHECK_INT(h[1], 5);
    CHECK_INT(lf_ws_text_header(300, h), 4);
    CHECK_INT(h[1], 126);
    CHECK_INT(h[2] * 256 + h[3], 300);
    CHECK_INT(lf_ws_text_header(70000, h), 10);
    CHECK_INT(h[1], 127);
}

int main(void)
{
    RUN(test_sha1_vectors);
    RUN(test_base64);
    RUN(test_rfc6455_accept);
    RUN(test_frame_header);
    TEST_DONE("test_ws");
}
