cd /data/lifeline || exit 1
rm -rf /tmp/lfsc; mkdir -p /tmp/lfsc
sh system/stop.sh >/dev/null 2>&1
sh system/start.sh -v 90 -g 80 -L 85 > /tmp/lfsc/start.log 2>&1
bin/lfrec -p 41 -o /tmp/lfsc/run -d 55.0 &
bin/lfnow start > /tmp/lfsc/faults.log
on -p 10f bin/lfinput -d 54.0 -a > /tmp/lfsc/input.log 2>&1 &
slay -f camrx; sleep 0.5
bin/lfnow clip >> /tmp/lfsc/faults.log
on -u 1105 -p 22f bin/camrx -r /tmp/lfclips/cam_phone_glance_lizard.lfc > /tmp/lfsc/camrx.log 2>&1 &
sleep 55.5
pidin -F '%N %a %U' > /tmp/lfsc/pids_end.txt
cp /tmp/lifeline_*.log /tmp/lfsc/ 2>/dev/null
sh system/stop.sh >/dev/null 2>&1
ls /tmp/lfsc
