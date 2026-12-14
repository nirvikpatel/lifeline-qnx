#!/bin/sh
# Integration test on the VM (no camera): vehsim at 90 km/h with a lead car, vctl and fallback_brake under their
# own user IDs, supervisor, and fake_ai reporting closed eyes after 3 s. Expected: drowsiness -> sleep ->
# unresponsive -> EF -> standstill. Optional fault: kill vctl during the EF (fallback_brake must stop the car).
# Usage (from /data/lifeline): sh tools/itest_ef.sh [kill_vctl_at_s]
cd /data/lifeline || exit 1
KILL_AT=${1:-0}
UID_VCTL=1101
UID_FB=1102
slay -f vehsim vctl fallback_brake supervisor fake_ai dsm_ai camrx ecall >/dev/null 2>&1
sleep 1
export LF_LOG_STDERR=1
./bin/vehsim -v 90 -g 60 -L 90 > /tmp/it_vehsim.log 2>&1 &
sleep 1
on -u $UID_VCTL ./bin/vctl > /tmp/it_vctl.log 2>&1 &
sleep 0.5
on -u $UID_FB ./bin/fallback_brake > /tmp/it_fb.log 2>&1 &
./bin/supervisor > /tmp/it_sup.log 2>&1 &
./bin/ecall > /tmp/it_ecall.log 2>&1 &
sleep 1.5
./bin/fake_ai -d 40 -e 3 > /tmp/it_ai.log 2>&1 &
i=0
while [ $i -lt 34 ]; do
    sleep 1
    i=$((i + 1))
    printf 't=%2ds ' $i
    cat /dev/lifeline/state | sed 's/,"face_conf.*vctl_phase/ ... "vctl_phase/'
    cat /dev/lifeline/vehicle | sed 's/"lat".*//'
    if [ "$KILL_AT" -gt 0 ] && [ $i -eq "$KILL_AT" ]; then
        echo "*** slay vctl"
        slay -f vctl
    fi
done
slay -f vehsim vctl fallback_brake supervisor fake_ai ecall >/dev/null 2>&1
echo "--- supervisor events"; grep -E 'event|connected' /tmp/it_sup.log
echo "--- vctl"; cat /tmp/it_vctl.log
echo "--- fallback_brake"; cat /tmp/it_fb.log
echo "--- vehsim"; cat /tmp/it_vehsim.log
echo "--- ecall"; cat /tmp/it_ecall.log
