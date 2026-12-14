cd /data/lifeline || exit 1
rm -rf /tmp/lfsc; mkdir -p /tmp/lfsc
sh system/stop.sh >/dev/null 2>&1
LF_NO_AI=1 sh system/start.sh -v 90 -g 80 -L 85 > /tmp/lfsc/start.log 2>&1
cat > /tmp/lfsc/ai.txt <<'EOF'
0 0 0.9 0.9 0.9 0.9
5 0 0.05 0.9 0.72 0.9
EOF
on -p 41f bin/lfrec -o /tmp/lfsc/run -d 41.0 &
bin/lfnow start > /tmp/lfsc/faults.log
on -p 10f bin/lfinput -d 40.0 -a > /tmp/lfsc/input.log 2>&1 &
on -p 18f bin/fake_ai -s /tmp/lfsc/ai.txt -d 40.0 > /tmp/lfsc/ai.log 2>&1 &
( sleep 12.00; bin/lfnow hog >> /tmp/lfsc/faults.log; pidin -F '%N %a' > /tmp/lfsc/pids_before_hog.txt; bin/hog -p 40 -t 2 -d 15 >> /tmp/lfsc/faults.log 2>&1 ) &
( sleep 13.00; on -p 42f tracelogger -s 4 -F1 -F2 -S 32M -f /tmp/lfsc/trace.kev > /tmp/lfsc/tracelogger.log 2>&1; sdp/traceprinter -f /tmp/lfsc/trace.kev > /tmp/lfsc/trace_print.txt 2>&1 ) &
sleep 41.5
while pidin -F '%N' | grep -q -e tracelogger -e traceprinter; do sleep 1; done
pidin -F '%N %a %U' > /tmp/lfsc/pids_end.txt
cp /tmp/lifeline_*.log /tmp/lfsc/ 2>/dev/null
sh system/stop.sh >/dev/null 2>&1
ls /tmp/lfsc
