#!/bin/sh
# Stop Lifeline: SLM stops all components when it exits; then make sure nothing is left (a running binary
# cannot be replaced by the next deploy).
slay -f slm >/dev/null 2>&1
P="bridge dsm_ai camrx ecall supervisor fallback_brake vctl vehsim fake_ai lfrec lfinput hog forge_actuator"
i=0
while [ $i -lt 25 ]; do
    left=0
    for n in $P slm; do pidin -p $n >/dev/null 2>&1 && pidin -F '%N' -p $n | grep -q $n && left=1; done
    [ $left = 0 ] && break
    slay -f $P >/dev/null 2>&1
    sleep 0.2
    i=$((i + 1))
done
echo "stopped"
