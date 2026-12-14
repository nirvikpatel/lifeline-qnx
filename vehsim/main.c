/* vehsim: the simulated vehicle (plant). Stands in for the car, its actuators and the driver's controls.
 *
 * Threads:
 *   physics  FIFO 60  10 ms re-armed absolute timer: arbitration, vm_step, publish /lifeline_vehicle
 *   resmgr   (priority inherited from clients)  /dev/lifeline/vehicle: read = one-line JSON state,
 *            devctl DCMD_LF_ACTUATE = actuator command, accepted only from the vctl and fallback_brake
 *            user IDs (client credentials via ConnectClientInfo; Requirement 9.4)
 *   input    FIFO 24  TCP 5601 driver inputs from host/drive.py, validated; stale after 200 ms
 *
 * Arbitration (design.md, vehsim): fallback_brake latches as the source after its takeover flag; otherwise a
 * fresh vctl command (< 100 ms old, not RELEASE) is applied; otherwise the driver's inputs.
 *
 * Usage: vehsim [-c conf] [-v start_kmh] [-g lead_gap_m] [-L lead_kmh] [-p t:kmh,t:kmh,...] [-S] [-R]
 *   -S  straight road (tests)      -R  also accept root as vctl/fallback (development only, logged)
 */
/* sys/iofunc.h first: it sets RESMGR_OCB_T to iofunc_ocb_t before resmgr.h is read. */
#include <sys/iofunc.h>

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iofunc.h>
#include <sys/socket.h>
#include <unistd.h>

#include "core/vehmodel.h"
#include "lf_conf.h"
#include "lf_ipc.h"
#include "lf_log.h"
#include "lf_shm.h"
#include "lf_time.h"

#define DT_S 0.010f
#define VCTL_FRESH_NS (100 * LF_NS_PER_MS)
#define INPUT_FRESH_NS (200 * LF_NS_PER_MS)

static struct lf_conf g_conf;
static int g_allow_root;
static struct lf_shm_vehicle *g_shm;

/* Shared between threads, protected by g_lock (short critical sections only). */
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static struct lf_actuate_cmd g_vctl_cmd, g_fb_cmd;
static uint64_t g_vctl_ns, g_fb_ns;
static int g_fb_latched;
static struct lf_driver_inputs g_in;
static uint64_t g_in_ns;
static uint32_t g_rejected_cmds, g_rejected_inputs;
static struct lf_vehicle_state g_state; /* last published, for /dev/lifeline/vehicle reads */

/* ---------------------------------------------------------------- validation */
static int is_finite(float v) { return v == v && v < 1e30f && v > -1e30f; }

static int valid_cmd(const struct lf_actuate_cmd *c)
{
    return (c->source == LF_SRC_VCTL || c->source == LF_SRC_FALLBACK) && (c->flags & ~LF_ACT_ALL) == 0 &&
           is_finite(c->steer_angle_rad) && fabsf(c->steer_angle_rad) <= VM_STEER_MAX_RAD &&
           is_finite(c->accel_mps2) && c->accel_mps2 <= VM_ACCEL_MAX && c->accel_mps2 >= -VM_DECEL_MAX;
}

static int valid_input(const struct lf_driver_inputs *in)
{
    return in->magic == LF_INPUT_MAGIC && in->version == LF_INPUT_VERSION && (in->flags & ~LF_IN_ALL) == 0 &&
           is_finite(in->steering) && fabsf(in->steering) <= 1.0f && is_finite(in->accelerator) &&
           in->accelerator >= 0 && in->accelerator <= 1.0f && is_finite(in->brake) && in->brake >= 0 && in->brake <= 1.0f;
}

/* ---------------------------------------------------------------- resource manager */
static int io_devctl(resmgr_context_t *ctp, io_devctl_t *msg, iofunc_ocb_t *ocb)
{
    int st = iofunc_devctl_default(ctp, msg, ocb);
    if (st != _RESMGR_DEFAULT) return st;
    if ((unsigned)msg->i.dcmd != (unsigned)DCMD_LF_ACTUATE) return ENOSYS;
    if (msg->i.nbytes < sizeof(struct lf_actuate_cmd) ||
        ctp->info.msglen < (long)(sizeof msg->i + sizeof(struct lf_actuate_cmd)))
        return EINVAL;
    struct lf_actuate_cmd c;
    memcpy(&c, _DEVCTL_DATA(msg->i), sizeof c);

    /* Authority: the client's effective user ID must be the one configured for the claimed source. */
    struct _client_info ci;
    int allowed = 0;
    if (ConnectClientInfo(ctp->info.scoid, &ci, 0) == 0) {
        const uid_t uid = ci.cred.euid;
        if (c.source == LF_SRC_VCTL) allowed = uid == (uid_t)g_conf.uid_vctl;
        if (c.source == LF_SRC_FALLBACK) allowed = uid == (uid_t)g_conf.uid_fallback;
        if (!allowed && uid == 0 && g_allow_root) allowed = 1;
        if (!allowed) {
            pthread_mutex_lock(&g_lock);
            uint32_t n = ++g_rejected_cmds;
            pthread_mutex_unlock(&g_lock);
            if (n <= 20 || n % 100 == 0)
                LF_WARN("rejected actuator command from pid %d uid %d (source %u), %u rejected so far",
                        ctp->info.pid, (int)uid, c.source, n);
            return EPERM;
        }
    } else {
        return EPERM;
    }
    if (!valid_cmd(&c)) {
        pthread_mutex_lock(&g_lock);
        g_rejected_cmds++;
        pthread_mutex_unlock(&g_lock);
        return EINVAL;
    }
    const uint64_t now = lf_now_ns();
    pthread_mutex_lock(&g_lock);
    if (c.source == LF_SRC_VCTL) {
        g_vctl_cmd = c;
        g_vctl_ns = now;
    } else {
        g_fb_cmd = c;
        g_fb_ns = now;
        if ((c.flags & LF_ACT_TAKEOVER) && !g_fb_latched) {
            g_fb_latched = 1;
            LF_WARN("fallback_brake took over the actuators");
        }
    }
    pthread_mutex_unlock(&g_lock);
    memset(&msg->o, 0, sizeof msg->o);
    return _RESMGR_PTR(ctp, &msg->o, sizeof msg->o);
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb)
{
    int st = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (st != EOK) return st;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE) return ENOSYS;
    static char buf[512]; /* resmgr thread only */
    struct lf_vehicle_state s;
    pthread_mutex_lock(&g_lock);
    s = g_state;
    pthread_mutex_unlock(&g_lock);
    int n = snprintf(buf, sizeof buf,
                     "{\"t_ms\":%llu,\"speed_kmh\":%.1f,\"lane_offset_m\":%.2f,\"lead_gap_m\":%.1f,"
                     "\"source\":%u,\"hazards\":%u,\"brake_hold\":%u,\"doors_unlocked\":%u,\"lat\":%.6f,"
                     "\"lon\":%.6f,\"rejected_cmds\":%u}\n",
                     (unsigned long long)(s.t_ns / LF_NS_PER_MS), s.speed_mps * 3.6, s.lane_offset_m,
                     s.lead_present ? s.lead_dist_m : -1.0f, s.cmd_source, (s.lamps & LF_LAMP_HAZARDS) ? 1u : 0u,
                     s.brake_hold, s.doors_unlocked, s.lat_deg, s.lon_deg, s.rejected_cmds);
    off_t off = ocb->offset;
    if (off >= n) {
        _IO_SET_READ_NBYTES(ctp, 0);
        return _RESMGR_NPARTS(0);
    }
    size_t len = (size_t)(n - off);
    if (len > msg->i.nbytes) len = msg->i.nbytes;
    ocb->offset += (off_t)len;
    _IO_SET_READ_NBYTES(ctp, len);
    return _RESMGR_PTR(ctp, buf + off, len);
}

static void *resmgr_thread(void *arg)
{
    (void)arg;
    static resmgr_connect_funcs_t cf;
    static resmgr_io_funcs_t io;
    static iofunc_attr_t attr;
    dispatch_t *dpp = dispatch_create();
    if (!dpp) {
        LF_ERR("dispatch_create: %s", strerror(errno));
        exit(1);
    }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &cf, _RESMGR_IO_NFUNCS, &io);
    io.devctl = io_devctl;
    io.read = io_read;
    iofunc_attr_init(&attr, S_IFCHR | 0666, NULL, NULL); /* anyone may open; devctl checks the user ID */
    resmgr_attr_t ra;
    memset(&ra, 0, sizeof ra);
    ra.nparts_max = 1;
    ra.msg_max_size = 1024;
    if (resmgr_attach(dpp, &ra, LF_VEHICLE_PATH, _FTYPE_ANY, 0, &cf, &io, &attr) == -1) {
        LF_ERR("resmgr_attach %s: %s", LF_VEHICLE_PATH, strerror(errno));
        exit(1);
    }
    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        dispatch_context_t *c = dispatch_block(ctp);
        if (!c) continue;
        ctp = c;
        dispatch_handler(ctp);
    }
    return NULL;
}

/* ---------------------------------------------------------------- driver inputs (TCP) */
static void *input_thread(void *arg)
{
    (void)arg;
    lf_set_fifo(LF_PRIO_VEHSIM_INPUT);
    int ls = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)g_conf.driver_input_port);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    setsockopt(ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    if (ls < 0 || bind(ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(ls, 1) != 0) {
        LF_ERR("driver input port %d: %s", g_conf.driver_input_port, strerror(errno));
        exit(1);
    }
    for (;;) {
        int fd = accept(ls, NULL, NULL);
        if (fd < 0) continue;
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        struct timeval tv = { 2, 0 };
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        LF_INFO("driver input connection");
        uint8_t buf[sizeof(struct lf_driver_inputs)];
        size_t have = 0;
        for (;;) {
            ssize_t r = recv(fd, buf + have, sizeof buf - have, 0);
            if (r <= 0) {
                if (r < 0 && errno == EINTR) continue;
                break;
            }
            have += (size_t)r;
            if (have < sizeof buf) continue;
            have = 0;
            struct lf_driver_inputs in;
            memcpy(&in, buf, sizeof in);
            pthread_mutex_lock(&g_lock);
            if (valid_input(&in)) {
                g_in = in;
                g_in_ns = lf_now_ns();
                pthread_mutex_unlock(&g_lock);
            } else {
                uint32_t n = ++g_rejected_inputs;
                pthread_mutex_unlock(&g_lock);
                if (in.magic != LF_INPUT_MAGIC) { /* cannot resynchronise a fixed-size stream */
                    LF_WARN("bad driver input magic, closing connection");
                    break;
                }
                if (n <= 20) LF_WARN("invalid driver input rejected (%u so far)", n);
            }
        }
        LF_INFO("driver input connection closed");
        close(fd);
    }
    return NULL;
}

/* ---------------------------------------------------------------- physics */
static int parse_profile(const char *s, struct vm_profile_pt *p, int max)
{
    int n = 0;
    while (s && *s && n < max) {
        float t, v;
        if (sscanf(s, "%f:%f", &t, &v) != 2) return -1;
        p[n].t_s = t;
        p[n].v_mps = v / 3.6f;
        n++;
        s = strchr(s, ',');
        if (s) s++;
    }
    return n;
}

int main(int argc, char **argv)
{
    const char *conf_path = lf_conf_default_path(), *profile = NULL;
    float start_kmh = -1, gap = 0, lead_kmh = 0;
    int straight = 0, opt;
    while ((opt = getopt(argc, argv, "c:v:g:L:p:SR")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 'v': start_kmh = (float)atof(optarg); break;
        case 'g': gap = (float)atof(optarg); break;
        case 'L': lead_kmh = (float)atof(optarg); break;
        case 'p': profile = optarg; break;
        case 'S': straight = 1; break;
        case 'R': g_allow_root = 1; break;
        default:
            fprintf(stderr, "usage: %s [-c conf] [-v kmh] [-g gap_m] [-L lead_kmh] [-p t:kmh,...] [-S] [-R]\n", argv[0]);
            return 2;
        }
    }
    lf_log_init("vehsim", 0);
    char err[256];
    if (lf_conf_load(conf_path, &g_conf, err, sizeof err) != 0) {
        LF_ERR("config: %s", err);
        return 1;
    }
    if (g_allow_root) LF_WARN("-R: root may command the vehicle (development only)");
    if (start_kmh < 0) start_kmh = (float)g_conf.sim_start_speed_kmh;

    static struct vm_world w;
    memset(&w, 0, sizeof w);
    if (straight) vm_road_straight(&w.road, 20000);
    vm_world_init(&w, start_kmh / 3.6f, gap, lead_kmh / 3.6f);
    if (profile) {
        struct vm_profile_pt p[VM_MAX_PROFILE];
        int n = parse_profile(profile, p, VM_MAX_PROFILE);
        if (n <= 0) {
            LF_ERR("bad lead profile '%s' (expected t_s:kmh,...)", profile);
            return 1;
        }
        vm_lead_profile(&w, p, n);
    }

    void *p;
    if (lf_shm_create(LF_SHM_VEHICLE, sizeof *g_shm, &p) != 0) {
        LF_ERR("shm %s: %s", LF_SHM_VEHICLE, strerror(errno));
        return 1;
    }
    g_shm = p;
    int rc = lf_set_fifo(LF_PRIO_VEHSIM);
    if (rc) LF_WARN("SCHED_FIFO %d: %s", LF_PRIO_VEHSIM, strerror(rc));
    if (lf_proc_announce("vehsim") != 0) LF_WARN("announce: %s", strerror(errno));

    pthread_t t1, t2;
    if (pthread_create(&t1, NULL, resmgr_thread, NULL) != 0 || pthread_create(&t2, NULL, input_thread, NULL) != 0) {
        LF_ERR("pthread_create failed");
        return 1;
    }

    int chid = ChannelCreate(_NTO_CHF_PRIVATE);
    int coid = ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    struct lf_period per;
    if (chid == -1 || coid == -1 || lf_period_init(&per, coid, LF_PULSE_TIMER, LF_PRIO_VEHSIM, 10 * LF_NS_PER_MS, 0)) {
        LF_ERR("timer setup: %s", strerror(errno));
        return 1;
    }
    LF_INFO("vehsim running: start %.0f km/h, lead %s, %s road", start_kmh, gap > 0 ? "yes" : "no",
            straight ? "straight" : "demo");

    float set_speed = 0;
    uint16_t last_flags = 0;
    unsigned src_prev = LF_SRC_DRIVER;
    uint8_t doors = 0;
    for (;;) {
        struct _pulse pl;
        if (MsgReceive(chid, &pl, sizeof pl, NULL) != 0) continue;
        const uint64_t now = lf_now_ns();
        lf_period_tick(&per, now);

        struct lf_actuate_cmd vc, fc;
        struct lf_driver_inputs in;
        uint64_t vns, ins, fns;
        int latched;
        uint32_t rej_c, rej_i;
        pthread_mutex_lock(&g_lock);
        vc = g_vctl_cmd;
        fc = g_fb_cmd;
        vns = g_vctl_ns;
        fns = g_fb_ns;
        latched = g_fb_latched;
        in = g_in;
        ins = g_in_ns;
        rej_c = g_rejected_cmds;
        rej_i = g_rejected_inputs;
        pthread_mutex_unlock(&g_lock);

        const int in_fresh = ins && now - ins < INPUT_FRESH_NS;
        if (!in_fresh) memset(&in, 0, sizeof in); /* Requirement 11.3: stale inputs = no input */
        /* Set speed: edges of the set +/- buttons, 5 km/h steps; Assisted Mode on sets it to the current speed. */
        const uint16_t edges = in.flags & ~last_flags;
        if ((edges & LF_IN_ASSIST_ON) && set_speed < 1) set_speed = w.ego.v;
        if (edges & LF_IN_SET_UP) set_speed += 5 / 3.6f;
        if ((edges & LF_IN_SET_DOWN) && set_speed >= 5 / 3.6f) set_speed -= 5 / 3.6f;
        if (set_speed > 130 / 3.6f) set_speed = 130 / 3.6f;
        last_flags = in.flags;

        struct vm_cmd cmd;
        unsigned src;
        uint16_t act_flags = 0;
        if (latched) {
            src = LF_SRC_FALLBACK;
            act_flags = fc.flags;
            cmd.steer_rad = fc.steer_angle_rad;
            cmd.accel_mps2 = fc.accel_mps2;
            if (!fns || now - fns > VCTL_FRESH_NS) {
                /* Fallback latched but silent (restarting): keep stopping, then hold. The plant's own last
                 * line of defence; the car never reverts to "no command" once an emergency stop is latched. */
                act_flags = (uint16_t)(LF_ACT_HAZARDS | (w.ego.v < 0.05f ? (LF_ACT_BRAKE_HOLD | LF_ACT_DOORS_UNLOCK) : 0));
                cmd.accel_mps2 = -(float)g_conf.fallback_decel_mps2_x10 / 10.0f;
            }
        } else if (vns && now - vns < VCTL_FRESH_NS && !(vc.flags & LF_ACT_RELEASE)) {
            src = LF_SRC_VCTL;
            act_flags = vc.flags;
            cmd.steer_rad = vc.steer_angle_rad;
            cmd.accel_mps2 = vc.accel_mps2;
        } else {
            src = LF_SRC_DRIVER;
            cmd = vm_driver_cmd(in.steering, in.accelerator, in.brake, w.ego.v);
        }
        cmd.brake_hold = (act_flags & LF_ACT_BRAKE_HOLD) != 0;
        if (act_flags & LF_ACT_DOORS_UNLOCK) doors = 1;
        if (src != src_prev) {
            LF_INFO("command source %u -> %u at %.1f km/h", src_prev, src, w.ego.v * 3.6);
            src_prev = src;
        }
        vm_step(&w, &cmd, DT_S);

        struct lf_vehicle_state s;
        memset(&s, 0, sizeof s);
        s.t_ns = now;
        s.step = per.releases;
        s.x_m = w.ego.x;
        s.y_m = w.ego.y;
        vm_gnss(g_conf.sim_origin_lat_deg, g_conf.sim_origin_lon_deg, w.ego.x, w.ego.y, &s.lat_deg, &s.lon_deg);
        s.heading_rad = (float)w.ego.psi;
        s.speed_mps = w.ego.v;
        s.accel_mps2 = w.ego.a;
        s.steer_angle_rad = w.ego.delta;
        s.road_s_m = (float)w.ego.s;
        s.lane_offset_m = w.ego.offset;
        s.heading_err_rad = w.ego.heading_err;
        s.road_curvature = w.ego.curvature;
        s.lead_present = (uint8_t)w.lead.present;
        s.lead_dist_m = vm_lead_gap(&w);
        s.lead_speed_mps = w.lead.v;
        s.lamps = (uint8_t)(((act_flags & LF_ACT_HAZARDS) ? LF_LAMP_HAZARDS : 0) | (w.ego.a < -0.5f ? LF_LAMP_BRAKE : 0));
        s.doors_unlocked = doors;
        s.brake_hold = (uint8_t)(cmd.brake_hold && w.ego.v < 0.05f);
        s.cmd_source = (uint8_t)src;
        s.inputs_fresh = (uint8_t)in_fresh;
        s.input_flags = in.flags;
        s.in_steering = in.steering;
        s.in_accelerator = in.accelerator;
        s.in_brake = in.brake;
        s.set_speed_mps = set_speed;
        s.rejected_cmds = rej_c;
        s.rejected_inputs = rej_i;

        lf_seq_write_begin(&g_shm->lock);
        g_shm->st = s;
        lf_seq_write_end(&g_shm->lock);
        pthread_mutex_lock(&g_lock);
        g_state = s;
        pthread_mutex_unlock(&g_lock);
    }
}
