#!/bin/sh
# Start Lifeline under SLM (run as root from anywhere). slm and slmctl come from the SDP (deployed to sdp/).
# Usage: sh system/start.sh [vehsim args...]   e.g. sh system/start.sh -v 90 -g 80 -L 85
ROOT=/data/lifeline
cd $ROOT || exit 1
if [ -e /dev/slm-lifeline ]; then
    echo "Lifeline is already running (sh system/stop.sh first)"
    exit 1
fi
CONF=$ROOT/system/slm-lifeline.xml
cp $CONF /tmp/slm-lifeline.xml
if [ $# -gt 0 ]; then # override the vehsim scenario arguments
    sed "s|<SLM:args>-v 90 -g 80 -L 85</SLM:args>|<SLM:args>$*</SLM:args>|" $CONF > /tmp/slm-lifeline.xml
fi
if [ "$LF_NO_AI" = 1 ]; then # scenarios with scripted AI results (bin/fake_ai): no camera path
    sed -e '/<SLM:component name="dsm_ai">/,/<\/SLM:component>/d' \
        -e '/<SLM:component name="camrx">/,/<\/SLM:component>/d' /tmp/slm-lifeline.xml > /tmp/slm-lifeline2.xml
    mv /tmp/slm-lifeline2.xml /tmp/slm-lifeline.xml
fi
if [ -n "$LF_AI_ENV" ]; then # extra environment for dsm_ai (e.g. LF_HOG_FILE=/tmp/lf_hog)
    sed "/<SLM:component name=\"dsm_ai\">/,/<\/SLM:component>/s|LF_LOG_STDERR=1|LF_LOG_STDERR=1 $LF_AI_ENV|" \
        /tmp/slm-lifeline.xml > /tmp/slm-lifeline2.xml
    mv /tmp/slm-lifeline2.xml /tmp/slm-lifeline.xml
fi
if [ -n "$LF_CONF_FILE" ]; then # another config file for every process (scenario overrides, e.g. ef_region)
    sed "s|<SLM:envvar>LF_LOG_STDERR=1|<SLM:envvar>LF_CONF=$LF_CONF_FILE</SLM:envvar><SLM:envvar>LF_LOG_STDERR=1|" \
        /tmp/slm-lifeline.xml > /tmp/slm-lifeline2.xml
    mv /tmp/slm-lifeline2.xml /tmp/slm-lifeline.xml
fi
CONF=/tmp/slm-lifeline.xml
rm -f /tmp/lifeline_*.log /tmp/lifeline_calibration
# Regions left by test runs as root would not be writable by the service user IDs.
rm -f /dev/shmem/lifeline_*
chmod -R a+rX $ROOT
# Output to a file, stdin from /dev/null: a background slm must not hold the caller's terminal (or ssh) open.
$ROOT/sdp/slm -n /dev/slm-lifeline -b 1 -R 10/min -V $CONF > /tmp/lifeline_slm.log 2>&1 < /dev/null &
i=0
while [ ! -e /dev/name/local/lifeline/sup ] && [ $i -lt 50 ]; do sleep 0.2; i=$((i + 1)); done
sleep 1
pidin -F "%a %b %N %p %J %U" | grep -E "vehsim|vctl|fallback|supervisor|ecall|camrx|dsm_ai|bridge" | grep -v grep
echo "dashboard: http://$(ifconfig vmx0 | sed -n 's/.*inet \([0-9.]*\).*/\1/p'):8080/"
