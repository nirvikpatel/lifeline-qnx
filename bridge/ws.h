/* Minimal WebSocket helpers (RFC 6455) for the bridge: handshake accept key (SHA-1 + base64) and server text
 * frames. Pure C, unit-tested in tests/test_ws.c. */
#ifndef LF_WS_H
#define LF_WS_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void lf_sha1(const void *data, size_t len, uint8_t out[20]);
/* out must hold 4 * ceil(len / 3) + 1 bytes. Returns the length written (without the NUL). */
size_t lf_base64(const uint8_t *in, size_t len, char *out);
/* Sec-WebSocket-Accept for a Sec-WebSocket-Key; out holds at least 29 bytes. */
void lf_ws_accept(const char *key, char out[29]);
/* Header of an unmasked server text frame for a payload of len bytes; returns the header size (2, 4 or 10). */
size_t lf_ws_text_header(size_t len, uint8_t hdr[10]);

#ifdef __cplusplus
}
#endif

#endif
