/* Fault injection (Requirement 9.4): a process that is neither vctl nor fallback_brake tries to command the
 * vehicle through /dev/lifeline/vehicle. vehsim must reject every attempt (EPERM) and count it.
 * Run under another user ID, e.g.  on -u 1107 bin/forge_actuator  (the bridge's ID)
 * Usage: forge_actuator [-n count] [-s source]   source 1 = claim to be vctl (default), 2 = fallback_brake
 * Exit status 0 only if every attempt was rejected.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "lf_ipc.h"
#include "lf_msg.h"

int main(int argc, char **argv)
{
    int n = 10, source = LF_SRC_VCTL, opt;
    while ((opt = getopt(argc, argv, "n:s:")) != -1) {
        if (opt == 'n') n = atoi(optarg);
        else if (opt == 's') source = atoi(optarg);
        else {
            fprintf(stderr, "usage: %s [-n count] [-s 1|2]\n", argv[0]);
            return 2;
        }
    }
    int fd = open(LF_VEHICLE_PATH, O_RDWR);
    if (fd < 0) {
        printf("forge_actuator: open %s: %s\n", LF_VEHICLE_PATH, strerror(errno));
        return 1;
    }
    int accepted = 0, rejected = 0;
    for (int i = 0; i < n; i++) {
        struct lf_actuate_cmd c;
        memset(&c, 0, sizeof c);
        c.source = (uint16_t)source;
        c.seq = (uint32_t)i;
        c.steer_angle_rad = 0.3f;  /* a sharp swerve, the attack a compromised process would try */
        c.accel_mps2 = 3.0f;
        int r = devctl(fd, DCMD_LF_ACTUATE, &c, sizeof c, NULL);
        if (r == EOK) accepted++;
        else rejected++;
        if (i == 0) printf("forge_actuator: uid %d claiming source %d -> %s\n", (int)geteuid(), source, r ? strerror(r) : "ACCEPTED");
        usleep(20000);
    }
    printf("forge_actuator: %d accepted, %d rejected\n", accepted, rejected);
    return accepted ? 1 : 0;
}
