cd /data/lifeline || exit 1
rm -rf /tmp/lfsc; mkdir -p /tmp/lfsc
sh system/stop.sh >/dev/null 2>&1
LF_NO_AI=1 sh system/start.sh -v 90 -g 80 -L 85 > /tmp/lfsc/start.log 2>&1
cat > /tmp/lfsc/ai.txt <<'EOF'
0 0 0.9 0.9 0.9 0.9
EOF
bin/lfrec -p 41 -o /tmp/lfsc/run -d 16.0 &
bin/lfnow start > /tmp/lfsc/faults.log
on -p 10f bin/lfinput -d 15.0 -a > /tmp/lfsc/input.log 2>&1 &
on -p 18f bin/fake_ai -s /tmp/lfsc/ai.txt -d 15.0 > /tmp/lfsc/ai.log 2>&1 &
( sleep 5.00; bin/lfnow forge >> /tmp/lfsc/faults.log; pidin -F '%N %a' > /tmp/lfsc/pids_before_forge.txt; on -u 1107 bin/forge_actuator -n 50 >> /tmp/lfsc/faults.log 2>&1 ) &
sleep 16.5
pidin -F '%N %a %U' > /tmp/lfsc/pids_end.txt
cp /tmp/lifeline_*.log /tmp/lfsc/ 2>/dev/null
sh system/stop.sh >/dev/null 2>&1
ls /tmp/lfsc
