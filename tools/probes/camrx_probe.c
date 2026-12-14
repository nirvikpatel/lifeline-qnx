/* G2 probe: minimal camrx. Accepts one camsend connection on TCP 5600, validates lf_frame_hdr, counts frames,
 * inter-arrival jitter and its own CPU time, answers echo messages, optionally decodes JPEG with stb_image.
 *
 * Usage: camrx_probe [-p port] [-d] [-o arrivals.csv]
 *   -d  decode JPEG frames (stb_image) to measure the decode cost on QNX
 *   -o  write one line per frame: seq,arrival_mono_ns,sender_ts_ns,payload_len,decode_ns
 * Prints one stats line per second and a summary when the sender closes the connection.
 * The header layout is the one in design.md; common/lf_msg.h will own it from Task 2.1.
 */
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "stb_image.h"

#define LF_FRAME_MAGIC   0x4D52464Cu /* 'LFRM' little-endian */
#define LF_FRAME_VERSION 1
#define LF_FMT_JPEG      1
#define LF_FMT_RGB24     2
#define LF_FMT_ECHO      0xFFFF
#define LF_MAX_W         1280
#define LF_MAX_H         720
#define LF_MAX_PAYLOAD   (LF_MAX_W * LF_MAX_H * 3)
#define MAX_FRAMES       100000 /* about 1.8 h at 15 fps */
#define STALL_NS         200000000ull

struct lf_frame_hdr {
    uint32_t magic;
    uint16_t version;
    uint16_t format;
    uint32_t seq;
    uint32_t payload_len;
    uint64_t sender_ts_ns;
    uint16_t width, height;
    uint32_t reserved;
};
_Static_assert(sizeof(struct lf_frame_hdr) == 32, "lf_frame_hdr must be 32 bytes");

static uint64_t ns_of(clockid_t c)
{
    struct timespec ts;
    clock_gettime(c, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

static int read_full(int fd, void *buf, size_t len)
{
    uint8_t *p = buf;
    while (len > 0) {
        ssize_t n = recv(fd, p, len, 0);
        if (n == 0) return 0;
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("recv");
            return -1;
        }
        p += n;
        len -= (size_t)n;
    }
    return 1;
}

static int write_full(int fd, const void *buf, size_t len)
{
    const uint8_t *p = buf;
    while (len > 0) {
        ssize_t n = send(fd, p, len, 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            perror("send");
            return -1;
        }
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

/* Returns NULL if the header is valid, otherwise the reason. */
static const char *validate(const struct lf_frame_hdr *h)
{
    if (h->magic != LF_FRAME_MAGIC) return "bad magic";
    if (h->version != LF_FRAME_VERSION) return "bad version";
    if (h->format == LF_FMT_ECHO) return h->payload_len == 0 ? NULL : "echo with payload";
    if (h->width == 0 || h->height == 0 || h->width > LF_MAX_W || h->height > LF_MAX_H) return "bad size";
    uint32_t raw = (uint32_t)h->width * h->height * 3u;
    if (h->format == LF_FMT_RGB24) return h->payload_len == raw ? NULL : "RGB24 length mismatch";
    if (h->format == LF_FMT_JPEG) return (h->payload_len > 0 && h->payload_len <= raw) ? NULL : "bad JPEG length";
    return "bad format";
}

static int cmp_u64(const void *a, const void *b)
{
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return (x > y) - (x < y);
}

static uint64_t pct(const uint64_t *sorted, size_t n, unsigned p)
{
    size_t i = (n * p + 99) / 100;
    return sorted[i ? i - 1 : 0];
}

int main(int argc, char **argv)
{
    int port = 5600, decode = 0, opt;
    const char *csv_path = NULL;
    while ((opt = getopt(argc, argv, "p:do:")) != -1) {
        switch (opt) {
        case 'p': port = atoi(optarg); break;
        case 'd': decode = 1; break;
        case 'o': csv_path = optarg; break;
        default:
            fprintf(stderr, "usage: %s [-p port] [-d] [-o arrivals.csv]\n", argv[0]);
            return 2;
        }
    }
    if (port < 1 || port > 65535) {
        fprintf(stderr, "bad port\n");
        return 2;
    }

    uint8_t *payload = malloc(LF_MAX_PAYLOAD);
    uint64_t *arrival = malloc(MAX_FRAMES * sizeof(uint64_t));
    uint64_t *gaps = malloc(MAX_FRAMES * sizeof(uint64_t));
    uint32_t *seqs = malloc(MAX_FRAMES * sizeof(uint32_t));
    uint32_t *lens = malloc(MAX_FRAMES * sizeof(uint32_t));
    uint64_t *dec = malloc(MAX_FRAMES * sizeof(uint64_t));
    uint64_t *sent = malloc(MAX_FRAMES * sizeof(uint64_t));
    if (!payload || !arrival || !gaps || !seqs || !lens || !dec || !sent) {
        fprintf(stderr, "out of memory\n");
        return 1;
    }

    int ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0) { perror("socket"); return 1; }
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (struct sockaddr *)&addr, sizeof addr) < 0) { perror("bind"); return 1; }
    if (listen(ls, 1) < 0) { perror("listen"); return 1; }
    printf("listening on %d (JPEG decode %s)\n", port, decode ? "on" : "off");
    fflush(stdout);

    int fd = accept(ls, NULL, NULL);
    if (fd < 0) { perror("accept"); return 1; }
    close(ls);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);

    size_t n = 0;
    uint64_t echoes = 0, errors = 0, seq_gaps = 0, bytes = 0;
    uint32_t last_seq = 0;
    int fmt_seen = 0;
    uint64_t cpu0 = ns_of(CLOCK_PROCESS_CPUTIME_ID), t0 = ns_of(CLOCK_MONOTONIC);
    uint64_t sec_start = t0, sec_frames = 0, sec_maxgap = 0, sec_cpu = cpu0;

    for (;;) {
        struct lf_frame_hdr h;
        int r = read_full(fd, &h, sizeof h);
        if (r <= 0) break;
        const char *why = validate(&h);
        if (why) {
            /* Without a valid length the stream cannot be resynchronised: close it. */
            fprintf(stderr, "header error: %s, closing\n", why);
            errors++;
            break;
        }
        if (h.format == LF_FMT_ECHO) {
            if (write_full(fd, &h, sizeof h) < 0) break;
            echoes++;
            continue;
        }
        if (read_full(fd, payload, h.payload_len) <= 0) break;
        uint64_t now = ns_of(CLOCK_MONOTONIC);
        uint64_t dns = 0;
        if (decode && h.format == LF_FMT_JPEG) {
            int w, hh, c;
            uint64_t d0 = ns_of(CLOCK_MONOTONIC);
            unsigned char *img = stbi_load_from_memory(payload, (int)h.payload_len, &w, &hh, &c, 3);
            dns = ns_of(CLOCK_MONOTONIC) - d0;
            if (!img || w != h.width || hh != h.height) errors++;
            stbi_image_free(img);
        }
        if (n > 0 && h.seq != last_seq + 1) seq_gaps++;
        last_seq = h.seq;
        fmt_seen = h.format;
        bytes += h.payload_len;
        if (n < MAX_FRAMES) {
            uint64_t gap = n ? now - arrival[n - 1] : 0;
            arrival[n] = now;
            seqs[n] = h.seq;
            lens[n] = h.payload_len;
            dec[n] = dns;
            sent[n] = h.sender_ts_ns;
            if (n) gaps[n - 1] = gap;
            if (gap > sec_maxgap) sec_maxgap = gap;
            n++;
        }
        sec_frames++;
        if (now - sec_start >= 1000000000ull) {
            uint64_t cpu = ns_of(CLOCK_PROCESS_CPUTIME_ID);
            printf("t=%5.0fs fps %5.1f max_gap %6.1f ms cpu %4.1f%%\n", (double)(now - t0) / 1e9,
                   (double)sec_frames * 1e9 / (double)(now - sec_start), (double)sec_maxgap / 1e6,
                   100.0 * (double)(cpu - sec_cpu) / (double)(now - sec_start));
            fflush(stdout);
            sec_start = now;
            sec_frames = 0;
            sec_maxgap = 0;
            sec_cpu = cpu;
        }
    }
    close(fd);

    uint64_t wall = (n > 1 ? arrival[n - 1] - arrival[0] : 1);
    uint64_t cpu = ns_of(CLOCK_PROCESS_CPUTIME_ID) - cpu0;
    uint64_t total_wall = ns_of(CLOCK_MONOTONIC) - t0;
    printf("summary: format %s, frames %zu, echoes %llu, header/decode errors %llu, seq gaps %llu\n",
           fmt_seen == LF_FMT_JPEG ? "JPEG" : fmt_seen == LF_FMT_RGB24 ? "RGB24" : "none", n,
           (unsigned long long)echoes, (unsigned long long)errors, (unsigned long long)seq_gaps);
    if (n > 1) {
        size_t g = n - 1, stalls = 0;
        for (size_t i = 0; i < g; i++) stalls += gaps[i] > STALL_NS;
        qsort(gaps, g, sizeof *gaps, cmp_u64);
        printf("summary: duration %.1f s, fps %.2f, %.2f MB/s, inter-arrival p50 %.1f p99 %.1f max %.1f ms, "
               "stalls >200 ms %zu\n",
               (double)wall / 1e9, (double)(n - 1) * 1e9 / (double)wall, (double)bytes / ((double)wall / 1e9) / 1e6,
               (double)pct(gaps, g, 50) / 1e6, (double)pct(gaps, g, 99) / 1e6, (double)gaps[g - 1] / 1e6, stalls);
    }
    printf("summary: camrx cpu %.2f s over %.1f s = %.1f%% of one core\n", (double)cpu / 1e9,
           (double)total_wall / 1e9, 100.0 * (double)cpu / (double)total_wall);
    if (decode && n) {
        uint64_t sum = 0, mx = 0;
        for (size_t i = 0; i < n; i++) { sum += dec[i]; if (dec[i] > mx) mx = dec[i]; }
        printf("summary: JPEG decode mean %.2f max %.2f ms\n", (double)sum / (double)n / 1e6, (double)mx / 1e6);
    }
    if (csv_path) {
        FILE *f = fopen(csv_path, "w");
        if (!f) { perror(csv_path); return 1; }
        fprintf(f, "seq,arrival_mono_ns,sender_ts_ns,payload_len,decode_ns\n");
        for (size_t i = 0; i < n; i++)
            fprintf(f, "%u,%llu,%llu,%u,%llu\n", seqs[i], (unsigned long long)arrival[i], (unsigned long long)sent[i], lens[i],
                    (unsigned long long)dec[i]);
        fclose(f);
    }
    return 0;
}
