#!/usr/bin/env python3
"""Task 10: guided live happy-path run with the real camera. Starts everything, opens the dashboard and the
MOCK emergency centre, tells you what to do with beeps, then checks the supervisor events.

Run in your own PowerShell window, sitting as for the demo (phone camera in front of you):
    py -3.12 tools\\live_run.py
The car drives itself in Assisted Mode at 90 km/h (scripted driver input on QNX, no keyboard needed).
Read the steps before pressing Enter; during the run only listen:
    ONE beep    = do the next action now
    TWO beeps   = back to looking at the screen
    THREE beeps = finished
Results: evidence/live/<run-id>/ (timing.csv, events, ecall log, report.md).
"""
import datetime
import subprocess
import sys
import time
import webbrowser
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lf_target  # noqa: E402
from scenario import Run, evaluate, environment  # noqa: E402

REPO = lf_target.REPO
TMP = "/tmp/lflive"
CAL_S = 35  # dsm_ai calibrates for 30 s from the first frame; 5 s margin
# (t after start, beeps, what to do)
STEPS = [
    (0, 0, "Look at the screen as if at the road (calibration, 35 s). Blink normally."),
    (CAL_S, 1, "Look DOWN at a phone in your lap: tilt the head down like reading it, but keep your face toward "
               "the camera (do not bend your body forward). Hold it."),
    (CAL_S + 6, 2, "Back to the screen. (A distraction warning should have sounded while you looked down.)"),
    (CAL_S + 15, 1, "Close your EYES (head straight) and keep them closed until the two beeps."),
    (CAL_S + 17, 2, "Open your eyes, look at the screen."),
    (CAL_S + 25, 1, "Close your EYES and let your HEAD DROP. Stay like that until the three beeps (about 25 s): "
                    "the car warns, then stops itself and sends the emergency record."),
]
END_S = CAL_S + 52
CHECKS = [
    {"type": "event_after", "name": "distraction warning after the phone glance", "event": "long_distraction",
     "from": f"t:{CAL_S}", "min_s": 2.9, "max_s": 5.5},
    {"type": "event_after", "name": "microsleep after the short eye closure", "event": "microsleep",
     "from": f"t:{CAL_S + 15}", "min_s": 0.9, "max_s": 3.5},
    {"type": "event_after", "name": "sleep after the final eye closure", "event": "sleep",
     "from": f"t:{CAL_S + 25}", "min_s": 2.9, "max_s": 5.0},
    {"type": "event_after", "name": "unresponsive after the final eye closure", "event": "unresponsive",
     "from": f"t:{CAL_S + 25}", "min_s": 5.9, "max_s": 8.0},
    {"type": "event_after", "name": "EF requested <= 5.0 s after the distinct warning phase started",
     "event": "ef_requested", "from": "event:unresponsive", "min_s": 2.9, "max_s": 5},
    {"type": "max_decel", "name": "deceleration <= 3.0 m/s^2", "max_mps2": 3},
    {"type": "max_lane_offset", "name": "lane kept during the stop", "max_m": 0.5},
    {"type": "standstill", "name": "car stopped, hazards on, brake hold"},
    {"type": "ecall_ack", "name": "emergency record acknowledged within 1 s of standstill", "max_ms": 1000},
    {"type": "vctl_misses", "name": "vctl deadline misses", "max": 0},
]


def beeps(n):
    try:
        import winsound
        for _ in range(n):
            winsound.Beep(1000 if n == 1 else 1500, 250 if n == 1 else 120)
            time.sleep(0.08)
    except (ImportError, RuntimeError):
        pass


def main():
    cfg = lf_target.load_target()
    ip = cfg["LF_TARGET"]
    print(__doc__.split("Read the steps")[0].split("\n\n", 1)[1].rstrip())
    print("\nWhat you will do (times after the start):")
    for t, n, what in STEPS:
        cue = {0: "start", 1: "ONE beep", 2: "TWO beeps"}[n]
        print(f"  {t:5.1f} s  {cue:<10} {what}")
    print(f"  {END_S:5.1f} s  THREE beeps finished.")

    print("\nStarting Lifeline on the VM ...", flush=True)
    lf_target.ssh(cfg, "cd /data/lifeline && sh system/stop.sh >/dev/null 2>&1; sh system/start.sh > /tmp/lflive_start.log 2>&1; "
                       "tail -1 /tmp/lflive_start.log", timeout=60, retries=0)
    psap = subprocess.Popen([sys.executable, str(REPO / "host" / "psap_mock.py")],
                            creationflags=getattr(subprocess, "CREATE_NEW_CONSOLE", 0))
    time.sleep(1)
    if "--synthetic" not in sys.argv:
        webbrowser.open(f"http://{ip}:8080/")
        webbrowser.open("http://localhost:9080")
    print(f"Dashboard http://{ip}:8080/ (click 'Enable sound') and the MOCK emergency centre are opening.")
    input("\nArrange the windows so you can see the dashboard, read the steps above, then press Enter ...")

    extra = ["--synthetic"] if "--synthetic" in sys.argv else []  # plumbing test without a person (checks fail)
    cam = subprocess.Popen([sys.executable, "-u", str(REPO / "host" / "camsend.py"), "--seconds", str(END_S + 20)]
                           + extra,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    for line in cam.stdout:
        if line.startswith("camera"):
            print("  " + line.strip(), flush=True)
        if line.startswith("connected"):
            break
    dur = END_S + 3
    # Restart Lifeline now: while you were reading, nobody drove and the simulated car coasted to a stop
    # (first live run 2026-12-07: speed 0, so speed gating suppressed every warning). The restart puts the car
    # back at 90 km/h and the scripted Assisted Mode input starts right after it. camsend reconnects by itself.
    script = "\n".join([
        "cd /data/lifeline || exit 1", f"rm -rf {TMP}; mkdir -p {TMP}",
        "sh system/stop.sh > /dev/null 2>&1", f"sh system/start.sh > {TMP}/start.log 2>&1",
        f"on -p 10f bin/lfinput -d {dur:.1f} -a > {TMP}/input.log 2>&1 &",
        f"bin/lfrec -o {TMP}/run -d {dur:.1f} &",
        f"bin/lfnow start > {TMP}/faults.log",
        f"touch {TMP}.started",
        f"sleep {dur + 1.5:.1f}",
        f"cp /tmp/lifeline_*.log {TMP}/ 2>/dev/null", f"ls {TMP}"]) + "\n"
    lf_target.ssh(cfg, f"rm -f {TMP}.done {TMP}.out {TMP}.started; cat > {TMP}.sh", input_text=script, retries=0,
                  timeout=30)
    # The launching ssh session can linger after starting the background job (see lf_target.run_detached);
    # the job runs either way, so do not wait for the session.
    launcher = subprocess.Popen(["ssh"] + lf_target._base_opts(cfg) + [lf_target.dest(cfg),
                                f"(sh {TMP}.sh > {TMP}.out 2>&1; touch {TMP}.done) < /dev/null > /dev/null 2>&1 &"],
                                stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    print("  restarting Lifeline with the car at 90 km/h, keep looking at the screen ...", flush=True)
    # The run's time base is lfnow "start" on QNX, right after the restart: wait for its marker (up to ~1 s late).
    for _ in range(40):
        r = lf_target.ssh(cfg, f"[ -f {TMP}.started ]", check=False, timeout=20, retries=0)
        if r.returncode == 0:
            break
        time.sleep(0.3)
    else:
        sys.exit("Lifeline did not restart on the VM (see /tmp/lflive/start.log)")
    t0 = time.monotonic()
    print("\n  RUNNING - look at the screen.", flush=True)
    for t, n, what in STEPS[1:]:
        time.sleep(max(0.0, t0 + t - time.monotonic()))
        beeps(n)
        print(f"  {t:5.1f} s  {what}", flush=True)
    time.sleep(max(0.0, t0 + END_S - time.monotonic()))
    beeps(3)
    print("\nFinished, you can relax. Collecting results ...", flush=True)
    cam.terminate()
    if launcher.poll() is None:
        launcher.kill()

    run_id = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    d = REPO / "evidence" / "live" / run_id
    for _ in range(30):
        r = lf_target.ssh(cfg, f"[ -f {TMP}.done ] && cat {TMP}.out", check=False, capture=True, timeout=20, retries=0)
        if r.returncode == 0:
            break
        time.sleep(2)
    files = [f for f in r.stdout.split() if f.endswith((".csv", ".log", ".txt"))]
    lf_target.scp_from(cfg, [f"{TMP}/{f}" for f in files], d)
    run = Run(d)
    lines = [f"# Live happy path (Task 10): run {run_id}", "",
             "Real camera (phone via LiteCam) -> camsend -> camrx + dsm_ai -> supervisor -> vctl -> vehsim -> ecall -> "
             "MOCK emergency centre. Assisted Mode at 90 km/h from scripted driver input (bin/lfinput -a).",
             f"Times are seconds after the start; the person acted on beeps at the listed times. Environment: "
             f"{environment()}.", "", "| Check | Result | Measured |", "|---|---|---|"]
    ok_all = True
    for c in CHECKS:
        try:
            good, msg = evaluate(run, c)
        except (ValueError, KeyError, IndexError) as e:
            good, msg = False, f"check error: {e}"
        ok_all &= good
        print(f"  {'pass' if good else 'FAIL'}  {c['name']}: {msg}")
        lines.append(f"| {c['name']} | {'pass' if good else '**FAIL**'} | {msg} |")
    lines += ["", "## Supervisor events", "", "| t (s) | event | detail | value |", "|---|---|---|---|"]
    for e in run.events:
        lines.append(f"| {(int(e['t_ms']) - run.t0) / 1000:.3f} | {e['event']} | {e['detail']} | {e['value']} |")
    (d / "report.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"\n{'PASS' if ok_all else 'FAIL'}: evidence/live/{run_id}/report.md")
    print("The MOCK emergency centre window can be closed now.")
    psap.poll()


if __name__ == "__main__":
    main()
