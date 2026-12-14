/* camrx: receives camera frames from host/camsend.py (TCP, lf_frame_hdr + JPEG or RGB24), stamps them with
 * the QNX CLOCK_MONOTONIC arrival time and publishes them to the /lifeline_frames ring. Subscribers (dsm_ai)
 * get a pulse per frame through MsgDeliverEvent, which never blocks camrx (Requirement 1.5).
 *
 * Usage: camrx [-c conf] [-P prio] [-r clip [-l]]
 *   -r clip  replay a recorded clip at its original frame timing instead of listening (Requirement 1.4)
 *   -l       loop the clip
 * Threads: main = channel lifeline/camrx (subscriptions, 1 s statistics timer); one network or replay thread.
 */
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "lf_clip.h"
#include "lf_conf.h"
#include "lf_frame.h"
#include "lf_ipc.h"
#include "lf_log.h"
#include "lf_shm.h"
#include "lf_time.h"

static struct lf_conf g_conf;
static struct lf_shm_frames *g_shm;

/* Current subscriber (one: dsm_ai). Protected by g_sub_lock. */
static pthread_mutex_t g_sub_lock = PTHREAD_MUTEX_INITIALIZER;
static int g_sub_valid;
static rcvid_t g_sub_rcvid;
static int g_sub_scoid;
static struct sigevent g_sub_ev;

/* Per-second statistics, written by the frame thread, read and reset by the main thread. */
static atomic_uint_fast32_t g_sec_frames;
static atomic_uint_fast64_t g_sec_max_gap_ns;
static atomic_uint_fast32_t g_sec_errors;

static void notify_subscriber(void)
{
    pthread_mutex_lock(&g_sub_lock);
    if (g_sub_valid && MsgDeliverEvent(g_sub_rcvid, &g_sub_ev) == -1) {
        LF_WARN("MsgDeliverEvent to subscriber failed (%s), dropping it", strerror(errno));
        g_sub_valid = 0;
    }
    pthread_mutex_unlock(&g_sub_lock);
}

/* ---------------------------------------------------------------- frame ring writer */
/* The slot after `latest` is written while frames are received; readers only read `latest`. */
static unsigned g_slot = 1;
static int g_slot_open;

static struct lf_frame_slot *slot_begin(void)
{
    if (!g_slot_open) {
        g_slot = (atomic_load(&g_shm->latest) + 1u) % LF_FRAME_SLOTS;
        lf_seq_write_begin(&g_shm->slot[g_slot].lock);
        g_slot_open = 1;
    }
    return &g_shm->slot[g_slot];
}

static void slot_abort(void)
{
    if (!g_slot_open) return;
    g_shm->slot[g_slot].len = 0;
    lf_seq_write_end(&g_shm->slot[g_slot].lock);
    g_slot_open = 0;
}

static uint64_t g_last_arrival;

static void slot_publish(const struct lf_frame_hdr *h, uint64_t arrival)
{
    struct lf_frame_slot *s = &g_shm->slot[g_slot];
    s->frame_seq = h->seq;
    s->format = h->format;
    s->width = h->width;
    s->height = h->height;
    s->len = h->payload_len;
    s->arrival_ns = arrival;
    lf_seq_write_end(&s->lock);
    g_slot_open = 0;
    atomic_store(&g_shm->latest, g_slot);
    atomic_fetch_add(&g_shm->published, 1);
    atomic_store(&g_shm->last_arrival_ns, arrival);

    if (g_last_arrival) {
        uint64_t gap = arrival - g_last_arrival;
        if (gap > atomic_load(&g_sec_max_gap_ns)) atomic_store(&g_sec_max_gap_ns, gap);
    }
    g_last_arrival = arrival;
    atomic_fetch_add(&g_sec_frames, 1);
    notify_subscriber();
}

static void count_error(void)
{
    atomic_fetch_add(&g_shm->rx_errors, 1);
    atomic_fetch_add(&g_sec_errors, 1);
}

/* ---------------------------------------------------------------- network receiver */
static long sock_read(void *ctx, void *buf, size_t n)
{
    int fd = *(int *)ctx;
    for (;;) {
        ssize_t r = recv(fd, buf, n, 0);
        if (r >= 0) return (long)r;
        if (errno != EINTR) return -1; /* includes EAGAIN from SO_RCVTIMEO: treat as a dead sender */
    }
}

static int send_all(int fd, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    while (n) {
        ssize_t r = send(fd, p, n, 0);
        if (r < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += r;
        n -= (size_t)r;
    }
    return 0;
}

static void serve_connection(int fd)
{
    for (;;) {
        struct lf_frame_slot *s = slot_begin();
        struct lf_frame_hdr h;
        enum lf_frame_status st = lf_frame_read(sock_read, &fd, &h, s->payload, sizeof s->payload);
        if (st == LF_FR_OK) {
            slot_publish(&h, lf_now_ns());
            continue;
        }
        if (st == LF_FR_ECHO) {
            if (send_all(fd, &h, sizeof h) != 0) break;
            continue; /* slot stays open for the next frame */
        }
        slot_abort();
        if (st == LF_FR_EOF) {
            LF_INFO("sender closed the connection");
        } else {
            if (st != LF_FR_IO_ERROR) count_error();
            LF_WARN("closing connection: %s%s%s", lf_frame_status_str(st), st == LF_FR_IO_ERROR ? ": " : "",
                    st == LF_FR_IO_ERROR ? strerror(errno) : "");
        }
        break;
    }
}

static void *net_thread(void *arg)
{
    (void)arg;
    int ls = socket(AF_INET, SOCK_STREAM, 0);
    if (ls < 0) {
        LF_ERR("socket: %s", strerror(errno));
        exit(1);
    }
    int one = 1;
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)g_conf.camera_port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 1) != 0) {
        LF_ERR("bind/listen on port %d: %s", g_conf.camera_port, strerror(errno));
        exit(1);
    }
    LF_INFO("listening on TCP %d", g_conf.camera_port);
    for (;;) {
        struct sockaddr_in peer;
        socklen_t plen = sizeof peer;
        int fd = accept(ls, (struct sockaddr *)&peer, &plen);
        if (fd < 0) {
            if (errno != EINTR) LF_WARN("accept: %s", strerror(errno));
            continue;
        }
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, sizeof one);
        struct timeval tv = { 2, 0 }; /* a sender silent for 2 s is gone (it sends at 15 fps) */
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        char ip[INET_ADDRSTRLEN] = "?";
        inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof ip);
        LF_INFO("connection from %s:%u", ip, (unsigned)ntohs(peer.sin_port));
        atomic_fetch_add(&g_shm->connections, 1);
        atomic_store(&g_shm->connected, 1);
        g_last_arrival = 0;
        serve_connection(fd);
        atomic_store(&g_shm->connected, 0);
        close(fd);
    }
    return NULL;
}

/* ---------------------------------------------------------------- clip replay */
static const char *g_clip;
static int g_loop;

static long file_read(void *ctx, void *buf, size_t n)
{
    size_t r = fread(buf, 1, n, (FILE *)ctx);
    if (r == 0 && ferror((FILE *)ctx)) return -1;
    return (long)r;
}

static void *replay_thread(void *arg)
{
    (void)arg;
    FILE *f = fopen(g_clip, "rb");
    struct lf_clip_file_hdr fh;
    if (!f || fread(&fh, sizeof fh, 1, f) != 1 || memcmp(fh.magic, LF_CLIP_MAGIC, 8) != 0 ||
        fh.version != LF_CLIP_VERSION) {
        LF_ERR("%s: not a clip file (or unreadable)", g_clip);
        exit(1);
    }
    LF_INFO("replaying %s (%u frames)%s", g_clip, fh.frames, g_loop ? ", looping" : "");
    atomic_store(&g_shm->connected, 1);
    uint64_t start = lf_now_ns() + 100 * LF_NS_PER_MS, last_off = 0, period = 66 * LF_NS_PER_MS;
    unsigned n = 0;
    for (;;) {
        uint64_t off;
        size_t r = fread(&off, sizeof off, 1, f);
        if (r != 1) {
            if (!g_loop || n == 0) break;
            fseek(f, (long)sizeof fh, SEEK_SET);
            start += last_off + period; /* next pass starts one frame period after the last frame */
            continue;
        }
        struct lf_frame_slot *s = slot_begin();
        struct lf_frame_hdr h;
        enum lf_frame_status st = lf_frame_read(file_read, f, &h, s->payload, sizeof s->payload);
        if (st != LF_FR_OK) {
            slot_abort();
            count_error();
            LF_ERR("%s: frame %u: %s", g_clip, n, lf_frame_status_str(st));
            break;
        }
        if (n && off > last_off) period = off - last_off;
        last_off = off;
        struct timespec due = lf_ns_to_ts(start + off);
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &due, NULL) == EINTR) {
        }
        slot_publish(&h, lf_now_ns());
        n++;
    }
    fclose(f);
    atomic_store(&g_shm->connected, 0);
    LF_INFO("replay finished after %u frames", n);
    return NULL;
}

/* ---------------------------------------------------------------- main: subscriptions and statistics */
static void on_stats(uint64_t now, uint64_t *last)
{
    uint64_t dt = now - *last;
    *last = now;
    uint32_t frames = (uint32_t)atomic_exchange(&g_sec_frames, 0);
    uint64_t gap = atomic_exchange(&g_sec_max_gap_ns, 0);
    uint32_t errors = (uint32_t)atomic_exchange(&g_sec_errors, 0);
    uint32_t fps100 = dt ? (uint32_t)((uint64_t)frames * 100u * LF_NS_PER_S / dt) : 0;
    atomic_store(&g_shm->fps_x100, fps100);
    atomic_store(&g_shm->max_gap_ms, lf_ns_to_ms(gap));
    if (atomic_load(&g_shm->connected) || frames || errors)
        LF_INFO("fps %u.%02u max_gap %u ms errors %u (total frames %llu, errors %u)", fps100 / 100, fps100 % 100,
                lf_ns_to_ms(gap), errors, (unsigned long long)atomic_load(&g_shm->published),
                (unsigned)atomic_load(&g_shm->rx_errors));
}

int main(int argc, char **argv)
{
    const char *conf_path = lf_conf_default_path();
    int prio = LF_PRIO_CAMRX, opt;
    while ((opt = getopt(argc, argv, "c:P:r:l")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 'P': prio = atoi(optarg); break;
        case 'r': g_clip = optarg; break;
        case 'l': g_loop = 1; break;
        default:
            fprintf(stderr, "usage: %s [-c conf] [-P prio] [-r clip [-l]]\n", argv[0]);
            return 2;
        }
    }
    lf_log_init("camrx", 0);
    char err[256];
    if (lf_conf_load(conf_path, &g_conf, err, sizeof err) != 0) {
        LF_ERR("config: %s", err);
        return 1;
    }
    int rc = lf_set_fifo(prio);
    if (rc) LF_WARN("SCHED_FIFO %d: %s (continuing at the inherited priority)", prio, strerror(rc));

    void *p;
    if (lf_shm_create(LF_SHM_FRAMES, sizeof *g_shm, &p) != 0) {
        LF_ERR("shm %s: %s", LF_SHM_FRAMES, strerror(errno));
        return 1;
    }
    g_shm = p;
    atomic_store(&g_shm->connected, 0);

    struct lf_server srv;
    if (lf_server_attach(&srv, LF_NAME_CAMRX) != 0) {
        LF_ERR("name_attach %s: %s", LF_NAME_CAMRX, strerror(errno));
        return 1;
    }
    /* after name_attach: only the instance that owns the name publishes its identity */
    if (lf_proc_announce("camrx") != 0) LF_WARN("announce: %s", strerror(errno));
    struct lf_period stats;
    if (lf_period_init(&stats, srv.self_coid, LF_PULSE_TIMER, prio, LF_NS_PER_S, 0) != 0) {
        LF_ERR("timer: %s", strerror(errno));
        return 1;
    }
    pthread_t t;
    if (pthread_create(&t, NULL, g_clip ? replay_thread : net_thread, NULL) != 0) {
        LF_ERR("pthread_create failed");
        return 1;
    }
    LF_INFO("camrx running at FIFO %d, %s", prio, g_clip ? "replay mode" : "network mode");

    uint64_t last_stats = lf_now_ns();
    for (;;) {
        union {
            union lf_srv_any any;
            struct lf_frame_subscribe sub;
            uint8_t raw[256];
        } msg;
        struct _msg_info info;
        size_t len = 0;
        long rcvid = lf_server_receive(&srv, &msg, sizeof msg, &info, &len);
        if (rcvid < 0) {
            LF_ERR("MsgReceive: %s", strerror(errno));
            return 1;
        }
        if (rcvid == 0) {
            if (msg.any.pulse.code == LF_PULSE_TIMER) {
                on_stats(lf_now_ns(), &last_stats);
                lf_period_tick(&stats, lf_now_ns());
            } else if (msg.any.pulse.code == _PULSE_CODE_DISCONNECT) {
                pthread_mutex_lock(&g_sub_lock);
                if (g_sub_valid && g_sub_scoid == info.scoid) {
                    g_sub_valid = 0;
                    LF_INFO("subscriber disconnected");
                }
                pthread_mutex_unlock(&g_sub_lock);
            }
            continue;
        }
        if (msg.any.hdr.type == LF_FRAME_SUBSCRIBE && len >= sizeof msg.sub && msg.sub.hdr.version == LF_MSG_VERSION) {
            pthread_mutex_lock(&g_sub_lock);
            g_sub_rcvid = rcvid;
            g_sub_scoid = info.scoid;
            g_sub_ev = msg.sub.ev;
            g_sub_valid = 1;
            pthread_mutex_unlock(&g_sub_lock);
            struct lf_ack ack = { { LF_FRAME_SUBSCRIBE, LF_MSG_VERSION }, 0 };
            MsgReply(rcvid, 0, &ack, sizeof ack);
            LF_INFO("subscriber pid %d registered", info.pid);
        } else {
            MsgError(rcvid, ENOSYS);
        }
    }
}
