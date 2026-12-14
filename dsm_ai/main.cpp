// dsm_ai: driver-state monitoring AI. Untrusted: it only estimates and reports, with confidence values; the
// supervisor decides. Runs under SCHED_SPORADIC (Requirement 9.1) below every safety-path process.
//
// Loop: camrx delivers a pulse per new frame (subscription with a registered event); dsm_ai copies the newest
// frame from /lifeline_frames (older ones are skipped), decodes JPEG, runs the pipeline and sends one
// LF_DSM_RESULT to the supervisor (lifeline/sup, higher priority, so the send rule holds).
//
// Usage: dsm_ai [-c conf] [-m models_dir] [-v] [-C] [-F prio] [-H hog_ms]
//   -v  print one CSV line per frame to stdout (Task 4.6)
//   -C  ignore a saved calibration and calibrate again
//   -F  run at SCHED_FIFO prio instead of SCHED_SPORADIC (for comparisons only)
//   -H  burn hog_ms of CPU per frame (fault injection, Task 12.1)
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <sched.h>
#include <unistd.h>
#include <vector>

#include <sys/dispatch.h>
#include <sys/neutrino.h>

#include "pipeline.h"
#include "stb_image.h"

extern "C" {
#include "lf_conf.h"
#include "lf_ipc.h"
#include "lf_log.h"
#include "lf_msg.h"
#include "lf_ring.h"
#include "lf_time.h"
}

namespace {

const char* kCalPath = "/tmp/lifeline_calibration";

struct SavedCal {
    uint32_t magic;
    float yaw0, pitch0, ih0, iv0, aspect;
};
constexpr uint32_t kCalMagic = 0x4C41434C;  // 'LCAL'

bool load_cal(lf::Calibration& c)
{
    FILE* f = std::fopen(kCalPath, "rb");
    if (!f) return false;
    SavedCal s{};
    const bool ok = std::fread(&s, sizeof s, 1, f) == 1 && s.magic == kCalMagic;
    std::fclose(f);
    if (ok) c.restore(s.yaw0, s.pitch0, s.ih0, s.iv0, s.aspect);
    return ok;
}

void save_cal(const lf::Calibration& c)
{
    SavedCal s{kCalMagic, c.yaw0, c.pitch0, c.iris_h0, c.iris_v0, c.open_aspect};
    FILE* f = std::fopen(kCalPath, "wb");
    if (!f) return;
    std::fwrite(&s, sizeof s, 1, f);
    std::fclose(f);
}

int set_sporadic()
{
    // Budget 60 ms per 100 ms at priority 18, then priority 6 (design.md process table).
    sched_param sp{};
    sp.sched_priority = LF_PRIO_AI_HIGH;
    sp.sched_ss_low_priority = LF_PRIO_AI_LOW;
    sp.sched_ss_max_repl = 8;
    sp.sched_ss_repl_period = lf_ns_to_ts(100 * LF_NS_PER_MS);
    sp.sched_ss_init_budget = lf_ns_to_ts(60 * LF_NS_PER_MS);
    return pthread_setschedparam(pthread_self(), SCHED_SPORADIC, &sp);
}

struct Links {
    int self_coid = -1;
    int cam_coid = -1;
    int sup_coid = -1;
    sigevent ev{};
    uint64_t last_frame_ns = 0;
};

void drop_cam(Links& k)
{
    if (k.cam_coid != -1) {
        MsgUnregisterEvent(&k.ev);
        name_close(k.cam_coid);
        k.cam_coid = -1;
    }
}

void subscribe(Links& k)
{
    if (k.cam_coid != -1) return;
    k.cam_coid = name_open(LF_NAME_CAMRX, 0);
    if (k.cam_coid == -1) return;
    SIGEV_PULSE_INIT(&k.ev, k.self_coid, SIGEV_PULSE_PRIO_INHERIT, LF_PULSE_FRAME, 0);
    if (MsgRegisterEvent(&k.ev, k.cam_coid) == -1) {
        LF_WARN("MsgRegisterEvent: %s", strerror(errno));
        name_close(k.cam_coid);
        k.cam_coid = -1;
        return;
    }
    lf_frame_subscribe m{};
    m.hdr.type = LF_FRAME_SUBSCRIBE;
    m.hdr.version = LF_MSG_VERSION;
    m.ev = k.ev;
    lf_ack ack{};
    if (MsgSend(k.cam_coid, &m, sizeof m, &ack, sizeof ack) == -1 || ack.status != 0) {
        LF_WARN("subscribe to camrx failed: %s", strerror(errno));
        drop_cam(k);
        return;
    }
    k.last_frame_ns = lf_now_ns();
    LF_INFO("subscribed to camrx frames");
}

void burn(uint32_t ms)
{
    const uint64_t end = lf_now_ns() + lf_ms_to_ns(ms);
    volatile uint64_t x = 0;
    while (lf_now_ns() < end) x = x + 1;
}

}  // namespace

int main(int argc, char** argv)
{
    const char* conf_path = lf_conf_default_path();
    const char* models = "/data/lifeline/models";
    bool verbose = false, fresh_cal = false;
    int fifo_prio = 0, hog_ms = 0, opt;
    while ((opt = getopt(argc, argv, "c:m:vCF:H:")) != -1) {
        switch (opt) {
        case 'c': conf_path = optarg; break;
        case 'm': models = optarg; break;
        case 'v': verbose = true; break;
        case 'C': fresh_cal = true; break;
        case 'F': fifo_prio = std::atoi(optarg); break;
        case 'H': hog_ms = std::atoi(optarg); break;
        default:
            std::fprintf(stderr, "usage: %s [-c conf] [-m models] [-v] [-C] [-F prio] [-H hog_ms]\n", argv[0]);
            return 2;
        }
    }
    lf_log_init("dsm_ai", 0);
    lf_conf conf;
    char err[256];
    if (lf_conf_load(conf_path, &conf, err, sizeof err) != 0) {
        LF_ERR("config: %s", err);
        return 1;
    }
    const int rc = fifo_prio ? lf_set_fifo(fifo_prio) : set_sporadic();
    if (rc) LF_WARN("scheduling (%s): %s", fifo_prio ? "FIFO" : "SPORADIC", strerror(rc));
    if (lf_proc_announce("dsm_ai") != 0) LF_WARN("announce: %s", strerror(errno));

    static lf::Pipeline pipe;  // large: keep it off the stack
    if (pipe.init(models, conf) != 0) return 1;
    if (!fresh_cal && load_cal(pipe.calibration())) LF_INFO("using saved calibration from %s", kCalPath);

    // Private channel with fixed priority: receiving a pulse must not change the sporadic thread's priority.
    const int chid = ChannelCreate(_NTO_CHF_PRIVATE | _NTO_CHF_FIXED_PRIORITY);
    Links k;
    k.self_coid = chid == -1 ? -1 : ConnectAttach(0, 0, chid, _NTO_SIDE_CHANNEL, 0);
    lf_period tick;
    if (k.self_coid == -1 || lf_period_init(&tick, k.self_coid, LF_PULSE_TIMER, LF_PRIO_AI_HIGH, LF_NS_PER_S, 0) != 0) {
        LF_ERR("channel/timer setup: %s", strerror(errno));
        return 1;
    }

    const void* ring = nullptr;
    static uint8_t frame[LF_FRAME_MAX_PAYLOAD];
    uint64_t last_pub = 0;
    uint32_t sent = 0, frames = 0, lost_sends = 0;
    bool was_calibrating = !pipe.calibration().done();
    if (verbose)
        std::printf("seq,arrival_ms,proc_ms,detected,presence,rms_cm,face,face_conf,eye_l,eye_r,eye_conf,yaw,pitch,"
                    "roll,gaze_yaw,gaze_pitch,zone,gaze_conf,calibrating\n");
    LF_INFO("dsm_ai running (%s), models %s", fifo_prio ? "FIFO" : "SPORADIC 18/6, 60 ms per 100 ms", models);

    for (;;) {
        _pulse p;
        if (MsgReceive(chid, &p, sizeof p, nullptr) != 0) continue;  // only pulses arrive on this channel
        const uint64_t now = lf_now_ns();
        if (p.code == LF_PULSE_TIMER) {
            lf_period_tick(&tick, now);
            if (!ring) ring = lf_ring_open();
            if (k.cam_coid != -1 && now - k.last_frame_ns > 2 * LF_NS_PER_S) drop_cam(k);  // camrx restarted?
            subscribe(k);
            if (k.sup_coid == -1) k.sup_coid = name_open(LF_NAME_SUP, 0);
            continue;
        }
        if (p.code != LF_PULSE_FRAME || !ring) continue;
        k.last_frame_ns = now;
        lf_frame_meta m;
        const int got = lf_ring_read_latest(ring, &last_pub, &m, frame, sizeof frame);
        if (got <= 0) continue;
        const uint64_t t0 = lf_now_ns();

        const uint8_t* rgb = frame;
        unsigned char* decoded = nullptr;
        int w = m.width, h = m.height;
        if (m.format == LF_FMT_JPEG) {
            int c = 0;
            decoded = stbi_load_from_memory(frame, static_cast<int>(m.len), &w, &h, &c, 3);
            if (!decoded || w != m.width || h != m.height) {
                stbi_image_free(decoded);
                LF_WARN("frame %u: JPEG decode failed", m.frame_seq);
                continue;
            }
            rgb = decoded;
        }
        lf_dsm_result r{};
        r.hdr.type = LF_DSM_RESULT;
        r.hdr.version = LF_MSG_VERSION;
        r.frame_seq = m.frame_seq;
        r.frame_arrival_ns = m.arrival_ns;
        lf::FrameDebug dbg;
        pipe.process(rgb, w, h, m.arrival_ns, r, dbg);
        stbi_image_free(decoded);
        if (hog_ms > 0) burn(static_cast<uint32_t>(hog_ms));
        if (const char* h = std::getenv("LF_HOG_FILE")) {  // runtime hog switch for fault scripts (Task 12.1)
            if (FILE* f = std::fopen(h, "r")) {
                int ms = 0;
                if (std::fscanf(f, "%d", &ms) == 1 && ms > 0 && ms < 10000) burn(static_cast<uint32_t>(ms));
                std::fclose(f);
            }
        }
        r.result_ns = lf_now_ns();
        r.processing_us = static_cast<uint32_t>((r.result_ns - t0) / 1000u);
        frames++;
        if (was_calibrating && pipe.calibration().done()) {
            save_cal(pipe.calibration());
            was_calibrating = false;
        }
        if (verbose)
            std::printf("%u,%.1f,%.1f,%d,%.3f,%.2f,%d,%.2f,%.2f,%.2f,%.2f,%.1f,%.1f,%.1f,%.1f,%.1f,%u,%.2f,%d\n",
                        r.frame_seq, static_cast<double>(r.frame_arrival_ns) / 1e6, r.processing_us / 1e3,
                        dbg.detected ? 1 : 0, dbg.presence, dbg.rms_cm, r.face_present, r.face_conf, r.eye_open_left,
                        r.eye_open_right, r.eye_conf, r.yaw_deg, r.pitch_deg, r.roll_deg, r.gaze_yaw_deg,
                        r.gaze_pitch_deg, r.gaze_zone, r.gaze_conf, r.calibrating);
        if (k.sup_coid != -1) {
            lf_ack ack{};
            if (MsgSend(k.sup_coid, &r, sizeof r, &ack, sizeof ack) == -1) {
                LF_WARN("send to supervisor failed: %s", strerror(errno));
                name_close(k.sup_coid);
                k.sup_coid = -1;
                lost_sends++;
            } else {
                sent++;
            }
        }
        if (frames % 150 == 0)
            LF_INFO("frames %u sent %u lost %u, last processing %.1f ms", frames, sent, lost_sends,
                    r.processing_us / 1e3);
    }
}
