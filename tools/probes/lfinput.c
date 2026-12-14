/* lfinput: scripted driver inputs for scenarios, sent to vehsim's driver-input port from the VM itself at 50 Hz
 * (the same lf_driver_inputs messages host/drive.py sends).
 * Usage: lfinput [-d seconds] [-a] [-k t:dur] [-b t:dur] [-g t:dur]
 *   -a        Assisted Mode switch on for the whole run
 *   -k t:dur  hold the I'm-OK button from t for dur seconds      -b brake, -g accelerator (same form)
 */
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include "lf_msg.h"
#include "lf_time.h"

struct win {
    double t, dur;
};

static int in_win(const struct win *w, double t) { return w->dur > 0 && t >= w->t && t < w->t + w->dur; }

int main(int argc, char **argv)
{
    double dur = 60;
    int assist = 0, opt, port = 5601;
    struct win ok = { 0, 0 }, brake = { 0, 0 }, gas = { 0, 0 };
    while ((opt = getopt(argc, argv, "d:ak:b:g:p:")) != -1) {
        switch (opt) {
        case 'd': dur = atof(optarg); break;
        case 'a': assist = 1; break;
        case 'k': sscanf(optarg, "%lf:%lf", &ok.t, &ok.dur); break;
        case 'b': sscanf(optarg, "%lf:%lf", &brake.t, &brake.dur); break;
        case 'g': sscanf(optarg, "%lf:%lf", &gas.t, &gas.dur); break;
        case 'p': port = atoi(optarg); break;
        default:
            fprintf(stderr, "usage: %s [-d s] [-a] [-k t:dur] [-b t:dur] [-g t:dur]\n", argv[0]);
            return 2;
        }
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0), one = 1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((uint16_t)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (int i = 0; i < 50; i++) {
        if (connect(fd, (struct sockaddr *)&a, sizeof a) == 0) break;
        usleep(100000);
    }
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    const uint64_t t0 = lf_now_ns(), period = 20 * LF_NS_PER_MS;
    uint32_t seq = 0;
    for (uint64_t next = t0; next < t0 + (uint64_t)(dur * 1e9); next += period) {
        struct timespec ts = lf_ns_to_ts(next);
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL);
        const double el = (double)(next - t0) / 1e9;
        struct lf_driver_inputs in;
        memset(&in, 0, sizeof in);
        in.magic = LF_INPUT_MAGIC;
        in.version = LF_INPUT_VERSION;
        in.seq = seq++;
        in.flags = (uint16_t)((assist ? LF_IN_ASSIST_ON : 0) | (in_win(&ok, el) ? LF_IN_OK_BUTTON : 0));
        in.brake = in_win(&brake, el) ? 0.6f : 0.0f;
        in.accelerator = in_win(&gas, el) ? 0.5f : 0.0f;
        in.sender_ts_ns = next;
        if (send(fd, &in, sizeof in, 0) != (ssize_t)sizeof in) {
            fprintf(stderr, "lfinput: send failed\n");
            return 1;
        }
    }
    close(fd);
    return 0;
}
