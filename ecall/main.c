/* ecall: sends the eCall-style emergency record when the car has stopped under the Emergency Function
 * (Requirement 10). Never contacts a real emergency number: the receiver is host/psap_mock.py.
 *
 * FIFO 26. Subscribes to the supervisor's "stopped" notification (registered pulse, delivered with
 * MsgDeliverEvent), then: LF_STATE_GET snapshot (events of the last 30 s) + /lifeline_vehicle (position,
 * heading) -> one JSON line over TCP to the PSAP mock, which answers {"ack": <record_id>}. Without an ack within
 * ecall_ack_timeout_ms it retries with backoff 1, 2, 4, 8 s, then every 8 s, logging every attempt (10.3).
 * Independent of bridge and the dashboard (10.4).
 *
 * Usage: ecall [-c conf] [-P prio] [-T]     -T: send one test record now and exit
 */
#include <arpa/inet.h>
#include <errno.h>
#include <math.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "../supervisor/core/sup_core.h" /* event and state names only */
#include "lf_conf.h"
#include "lf_ipc.h"
#include "lf_log.h"
#include "lf_shm.h"
#include "lf_time.h"

#define VEHICLE_ID "LFDEMO00000000001" /* fake, 17 characters like a VIN */

static struct lf_conf g_conf;

static int send_record(const char *json, size_t len, uint32_t id, char *why, size_t whylen)
{
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        snprintf(why, whylen, "socket: %s", strerror(errno));
        return -1;
    }
    struct timeval tv = { g_conf.ecall_ack_timeout_ms / 1000, (g_conf.ecall_ack_timeout_ms % 1000) * 1000 };
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv); /* also bounds connect() */
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)g_conf.psap_port);
    inet_pton(AF_INET, g_conf.psap_host, &a.sin_addr);
    int ok = -1;
    if (connect(fd, (struct sockaddr *)&a, sizeof a) != 0) {
        snprintf(why, whylen, "connect %s:%d: %s", g_conf.psap_host, g_conf.psap_port, strerror(errno));
    } else if (send(fd, json, len, 0) != (ssize_t)len) {
        snprintf(why, whylen, "send: %s", strerror(errno));
    } else {
        char buf[128];
        ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
        if (n <= 0) {
            snprintf(why, whylen, "no acknowledgement within %d ms", g_conf.ecall_ack_timeout_ms);
        } else {
            buf[n] = '\0';
            unsigned got = 0;
            const char *p = strstr(buf, "\"ack\"");
            if (p && sscanf(p, "\"ack\" : %u", &got) != 1) sscanf(p, "\"ack\":%u", &got);
            if (p && got == id) ok = 0;
            else snprintf(why, whylen, "unexpected reply: %.60s", buf);
        }
    }
    close(fd);
    return ok;
}

static size_t build_record(char *out, size_t cap, uint32_t id, const struct lf_sup_snapshot *s,
                           const struct lf_vehicle_state *v, int test)
{
    struct timespec rt;
    clock_gettime(CLOCK_REALTIME, &rt);
    struct tm tm;
    gmtime_r(&rt.tv_sec, &tm);
    char utc[32];
    strftime(utc, sizeof utc, "%Y-%m-%dT%H:%M:%SZ", &tm);
    double heading = 90.0 - (double)v->heading_rad * 57.29577951308232; /* math angle -> compass, 0 = north */
    while (heading < 0) heading += 360.0;
    while (heading >= 360.0) heading -= 360.0;
    size_t n = (size_t)snprintf(out, cap,
        "{\"record_id\":%u,\"mock\":true,\"test\":%s,\"activation\":\"automatic\","
        "\"reason\":\"driver unresponsive, automatic emergency stop\",\"utc\":\"%s\","
        "\"position\":{\"lat\":%.6f,\"lon\":%.6f,\"simulated\":true},\"heading_deg\":%.0f,"
        "\"speed_kmh\":%.1f,\"vehicle_id\":\"%s\",\"propulsion\":\"electric (simulated)\",\"occupants\":1,"
        "\"hazards\":%s,\"doors_unlocked\":%s,\"driver_state\":\"%s\",\"stop_location\":\"%s (%s, offset %.1f m)\","
        "\"events_last_30s\":[",
        id, test ? "true" : "false", utc, v->lat_deg, v->lon_deg, heading, v->speed_mps * 3.6, VEHICLE_ID,
        (v->lamps & LF_LAMP_HAZARDS) ? "true" : "false", v->doors_unlocked ? "true" : "false",
        sup_state_name(s->state),
        fabsf(v->lane_offset_m) > lf_region_get(g_conf.ef_region)->lane_w_m / 2 + 0.9f ? "hard shoulder" : "in lane",
        lf_region_get(g_conf.ef_region)->label, (double)v->lane_offset_m);
    for (uint32_t i = 0; i < s->event_count && n + 96 < cap; i++) {
        const struct lf_event *e = &s->events[i];
        const double ago = (double)(s->now_ns - e->t_ns) / 1e9;
        const char *what = e->type == LF_EV_STATE ? sup_state_name(e->detail) : sup_event_name(e->type);
        n += (size_t)snprintf(out + n, cap - n, "%s{\"t_s\":%.1f,\"event\":\"%s\"}", i ? "," : "", -ago, what);
    }
    n += (size_t)snprintf(out + n, cap - n, "]}\n");
    return n < cap ? n : cap - 1;
}

/* Fetch the snapshot and vehicle state, then send until acknowledged. */
static void run_ecall(int sup_coid, const void *vp, uint32_t id, uint64_t stopped_ns, int test)
{
    static struct lf_sup_snapshot snap;
    memset(&snap, 0, sizeof snap);
    if (sup_coid != -1) {
        struct lf_msg_hdr q = { LF_STATE_GET, LF_MSG_VERSION };
        if (MsgSend(sup_coid, &q, sizeof q, &snap, sizeof snap) == -1) LF_WARN("LF_STATE_GET: %s", strerror(errno));
    }
    struct lf_vehicle_state vs;
    memset(&vs, 0, sizeof vs);
    if (vp) {
        const struct lf_shm_vehicle *v = vp;
        lf_seq_read(&v->lock, &vs, &v->st, sizeof vs, 8);
    }
    static char json[8192];
    const size_t len = build_record(json, sizeof json, id, &snap, &vs, test);
    unsigned backoff_s[] = { 1, 2, 4, 8 };
    for (unsigned attempt = 1;; attempt++) {
        char why[160] = "";
        const uint64_t t = lf_now_ns();
        if (send_record(json, len, id, why, sizeof why) == 0) {
            const double since = stopped_ns ? (double)(lf_now_ns() - stopped_ns) / 1e6 : -1;
            LF_INFO("record %u acknowledged on attempt %u (%.0f ms after standstill notification)", id, attempt, since);
            return;
        }
        const unsigned wait = backoff_s[attempt - 1 < 4 ? attempt - 1 : 3];
        LF_WARN("record %u attempt %u failed after %.0f ms: %s; retry in %u s", id, attempt,
                (double)(lf_now_ns() - t) / 1e6, why, wait);
        sleep(wait);
    }
}

static int subscribe(int *sup_coid, int self_coid, struct sigevent *ev)
{
    if (*sup_coid == -1) *sup_coid = name_open(LF_NAME_SUP, 0);
    if (*sup_coid == -1) return -1;
    SIGEV_PULSE_INIT(ev, self_coid, SIGEV_PULSE_PRIO_INHERIT, LF_PULSE_STOPPED, 0);
    struct lf_frame_subscribe m;
    memset(&m, 0, sizeof m);
    m.hdr.type = LF_SUBSCRIBE;
    m.hdr.version = LF_MSG_VERSION;
    struct lf_ack ack;
    if (MsgRegisterEvent(ev, *sup_coid) == -1) goto fail;
    m.ev = *ev;
    if (MsgSend(*sup_coid, &m, sizeof m, &ack, sizeof ack) == -1 || ack.status != 0) goto fail;
    LF_INFO("subscribed to the supervisor's stopped notification");
    return 0;
fail:
    LF_WARN("subscribe: %s", strerror(errno));
    name_close(*sup_coid);
    *sup_coid = -1;
    return -1;
}

int main(int argc, char **argv)
{
    const char *conf_path = lf_conf_default_path();
    int prio = LF_PRIO_ECALL, opt, test = 0;
    while ((opt = getopt(argc, argv, "c:P:T")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 'P': prio = atoi(optarg); break;
        case 'T': test = 1; break;
        default:
            fprintf(stderr, "usage: %s [-c conf] [-P prio] [-T]\n", argv[0]);
            return 2;
        }
    }
    lf_log_init("ecall", 0);
    char err[256];
    if (lf_conf_load(conf_path, &g_conf, err, sizeof err) != 0) {
        LF_ERR("config: %s", err);
        return 1;
    }
    int rc = lf_set_fifo(prio);
    if (rc) LF_WARN("SCHED_FIFO %d: %s", prio, strerror(rc));
    if (lf_proc_announce("ecall") != 0) LF_WARN("announce: %s", strerror(errno));
    const void *vp = NULL;
    int sup_coid = -1;
    uint32_t id = (uint32_t)(time(NULL) % 100000) * 10u; /* unique enough for a demo */

    if (test) {
        if (lf_shm_open_ro(LF_SHM_VEHICLE, sizeof(struct lf_shm_vehicle), &vp) != 0) vp = NULL;
        sup_coid = name_open(LF_NAME_SUP, 0);
        run_ecall(sup_coid, vp, id, 0, 1);
        return 0;
    }

    const int chid = ChannelCreate(_NTO_CHF_PRIVATE | _NTO_CHF_COID_DISCONNECT);
    const int self = chid == -1 ? -1 : ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct lf_period per;
    if (self == -1 || lf_period_init(&per, self, LF_PULSE_TIMER, prio, LF_NS_PER_S, 0) != 0) {
        LF_ERR("channel/timer: %s", strerror(errno));
        return 1;
    }
    struct sigevent ev;
    int subscribed = 0, sent_for_this_stop = 0;
    LF_INFO("ecall ready, PSAP mock at %s:%d", g_conf.psap_host, g_conf.psap_port);
    for (;;) {
        struct _pulse p;
        if (MsgReceive(chid, &p, sizeof p, NULL) != 0) continue;
        if (p.code == LF_PULSE_TIMER) {
            lf_period_tick(&per, lf_now_ns());
            if (!vp && lf_shm_open_ro(LF_SHM_VEHICLE, sizeof(struct lf_shm_vehicle), &vp) != 0) vp = NULL;
            if (!subscribed) subscribed = subscribe(&sup_coid, self, &ev) == 0;
            /* A new drive (car moving again) re-arms the record for the next stop. */
            if (vp && sent_for_this_stop) {
                const struct lf_shm_vehicle *v = vp;
                struct lf_vehicle_state vs;
                if (lf_seq_read(&v->lock, &vs, &v->st, sizeof vs, 8) == 0 && vs.speed_mps > 5.0f) sent_for_this_stop = 0;
            }
        } else if (p.code == _PULSE_CODE_COIDDEATH && p.value.sival_int == sup_coid) {
            LF_WARN("supervisor died; resubscribing when it is back");
            MsgUnregisterEvent(&ev);
            ConnectDetach(sup_coid);
            sup_coid = -1;
            subscribed = 0;
        } else if (p.code == LF_PULSE_STOPPED && !sent_for_this_stop) {
            const uint64_t t = lf_now_ns();
            LF_INFO("standstill under the EF: sending emergency record %u", id);
            sent_for_this_stop = 1;
            run_ecall(sup_coid, vp, id, t, 0);
            id++;
        }
    }
}
