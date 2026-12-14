cd /data/lifeline || exit 1
rm -rf /tmp/lfsc; mkdir -p /tmp/lfsc
sh system/stop.sh >/dev/null 2>&1
sed -e 's/^ef_region *=.*/ef_region = us/' config/lifeline.conf > /tmp/lfsc/lifeline.conf; chmod 644 /tmp/lfsc/lifeline.conf; chmod 755 /tmp/lfsc
LF_NO_AI=1 LF_CONF_FILE=/tmp/lfsc/lifeline.conf sh system/start.sh -v 105 -g 90 -L 105 > /tmp/lfsc/start.log 2>&1
cat > /tmp/lfsc/ai.txt <<'EOF'
0 0 0.9 0.9 0.9 0.9
5 0 0.05 0.9 0.72 0.9
EOF
bin/lfrec -p 41 -o /tmp/lfsc/run -d 43.0 &
bin/lfnow start > /tmp/lfsc/faults.log
on -p 10f bin/lfinput -d 42.0 -a > /tmp/lfsc/input.log 2>&1 &
on -p 18f bin/fake_ai -s /tmp/lfsc/ai.txt -d 42.0 > /tmp/lfsc/ai.log 2>&1 &
sleep 43.5
pidin -F '%N %a %U' > /tmp/lfsc/pids_end.txt
cp /tmp/lifeline_*.log /tmp/lfsc/ 2>/dev/null
sh system/stop.sh >/dev/null 2>&1
ls /tmp/lfsc
