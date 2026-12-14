/* fake_ai: test tool that stands in for dsm_ai and sends scripted LF_DSM_RESULT messages to the supervisor at
 * 15 fps, so scenarios can run without a camera. It is labelled as scripted AI in every report and is never
 * part of the demo system.
 *
 * Usage: fake_ai -s script [-d seconds]
 *        fake_ai [-d seconds] [-e eyes_closed_after_s] [-o off_road_after_s] [-z zone] [-l low_eye_conf_after_s]
 * Script lines (values hold until the next line; '#' comments):
 *   t_s zone eye_open eye_conf gaze_conf face_conf
 *   t_s stop            -> fake_ai exits (the AI "dies")
 * zone: 0 road, 1 cluster, 2 left mirror, 3 right mirror, 4 infotainment, 5 lap/phone, 6 other, 7 unknown
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "lf_ipc.h"
#include "lf_msg.h"
#include "lf_time.h"

#define MAX_ROWS 256

struct row {
    double t;
    int stop, zone;
    float eye_open, eye_conf, gaze_conf, face_conf;
};

static int load_script(const char *path, struct row *rows)
{
    FILE *f = fopen(path, "r");
    if (!f) {
        fprintf(stderr, "fake_ai: %s: %s\n", path, strerror(errno));
        return -1;
    }
    char line[256];
    int n = 0;
    while (fgets(line, sizeof line, f) && n < MAX_ROWS) {
        char *h = strchr(line, '#');
        if (h) *h = '\0';
        struct row r;
        memset(&r, 0, sizeof r);
        char word[16];
        if (sscanf(line, "%lf %15s", &r.t, word) != 2) continue;
        if (!strcmp(word, "stop")) {
            r.stop = 1;
        } else if (sscanf(line, "%lf %d %f %f %f %f", &r.t, &r.zone, &r.eye_open, &r.eye_conf, &r.gaze_conf,
                          &r.face_conf) != 6) {
            fprintf(stderr, "fake_ai: bad script line: %s", line);
            fclose(f);
            return -1;
        }
        rows[n++] = r;
    }
    fclose(f);
    return n;
}

int main(int argc, char **argv)
{
    double dur = 60, closed_after = -1, off_after = -1, low_eye_after = -1;
    int zone = LF_ZONE_LAP_PHONE, opt;
    const char *script = NULL;
    while ((opt = getopt(argc, argv, "s:d:e:o:z:l:")) != -1) {
        switch (opt) {
        case 's': script = optarg; break;
        case 'd': dur = atof(optarg); break;
        case 'e': closed_after = atof(optarg); break;
        case 'o': off_after = atof(optarg); break;
        case 'z': zone = atoi(optarg); break;
        case 'l': low_eye_after = atof(optarg); break;
        default:
            fprintf(stderr, "usage: %s -s script [-d s] | [-d s] [-e s] [-o s] [-z zone] [-l s]\n", argv[0]);
            return 2;
        }
    }
    static struct row rows[MAX_ROWS];
    int nrows = 0;
    if (script && (nrows = load_script(script, rows)) <= 0) return 2;

    int coid = -1;
    for (int i = 0; i < 50 && coid == -1; i++) {
        coid = name_open(LF_NAME_SUP, 0);
        if (coid == -1) usleep(100000);
    }
    if (coid == -1) {
        fprintf(stderr, "fake_ai: cannot open %s: %s\n", LF_NAME_SUP, strerror(errno));
        return 1;
    }
    const uint64_t t0 = lf_now_ns(), frame = 66666667ull;
    printf("fake_ai start %llu\n", (unsigned long long)(t0 / LF_NS_PER_MS));
    fflush(stdout);
    uint32_t seq = 0;
    int ri = -1;
    for (uint64_t next = t0; next < t0 + (uint64_t)(dur * 1e9); next += frame) {
        struct timespec ts = lf_ns_to_ts(next);
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
        const double el = (double)(next - t0) / 1e9;
        struct lf_dsm_result r;
        memset(&r, 0, sizeof r);
        r.hdr.type = LF_DSM_RESULT;
        r.hdr.version = LF_MSG_VERSION;
        r.frame_seq = ++seq;
        r.frame_arrival_ns = next;
        r.result_ns = lf_now_ns();
        if (script) {
            while (ri + 1 < nrows && rows[ri + 1].t <= el) ri++;
            if (ri >= 0 && rows[ri].stop) {
                printf("fake_ai stop at %.2f s\n", el);
                return 0;
            }
            const struct row *w = ri >= 0 ? &rows[ri] : NULL;
            r.face_present = w ? w->face_conf > 0.05f : 1;
            r.face_conf = w ? w->face_conf : 0.9f;
            r.eye_conf = w ? w->eye_conf : 0.9f;
            r.gaze_conf = w ? w->gaze_conf : 0.9f;
            r.eye_open_left = r.eye_open_right = w ? w->eye_open : 0.9f;
            r.gaze_zone = (uint8_t)(w ? w->zone : LF_ZONE_ROAD);
        } else {
            r.face_present = 1;
            r.face_conf = r.gaze_conf = 0.9f;
            r.eye_conf = (low_eye_after >= 0 && el >= low_eye_after) ? 0.1f : 0.9f;
            const int closed = closed_after >= 0 && el >= closed_after;
            r.eye_open_left = r.eye_open_right = closed ? 0.05f : 0.9f;
            r.gaze_zone = (off_after >= 0 && el >= off_after) ? (uint8_t)zone : LF_ZONE_ROAD;
        }
        struct lf_ack ack;
        if (MsgSend(coid, &r, sizeof r, &ack, sizeof ack) == -1) {
            fprintf(stderr, "fake_ai: send failed: %s\n", strerror(errno));
            name_close(coid);
            coid = name_open(LF_NAME_SUP, 0); /* supervisor restarted: reconnect */
        }
    }
    return 0;
}
