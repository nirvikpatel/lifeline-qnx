#!/usr/bin/env python3
"""Guided check of the camera AI (Task 4.6): prompts you through known head and eye movements while the webcam
streams to camrx + dsm_ai on the VM, then prints what dsm_ai measured in each step. Use it to confirm signs
(left/right, up/down), eye openness and the gaze zones before recording clips.

Run in your own PowerShell window (not an IDE terminal), sitting as you would in the demo:
    py -3.12 tools\\pose_check.py
The session is also recorded (recordings/pose_check.lfc + .json, git-ignored) so it can be scored again
after a dsm_ai change without a person in front of the camera:
    py -3.12 tools\\pose_check.py --replay
dsm_ai's numbers are saved to evidence/pose_check/latest.csv.
"""
import argparse
import json
import statistics as st
import struct
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lf_target  # noqa: E402

REPO = lf_target.REPO
CLIP = REPO / "recordings" / "pose_check.lfc"
MARKS = CLIP.with_suffix(".json")
STEPS = [  # (seconds, prompt, what dsm_ai should report)
    (14, "Look straight at the screen, as if at the road ahead (calibrating)", "yaw ~0, pitch ~0, zone road"),
    (5, "Turn your HEAD to YOUR LEFT (about 30 degrees)", "yaw clearly positive"),
    (5, "Turn your HEAD to YOUR RIGHT (about 30 degrees)", "yaw clearly negative"),
    (5, "Tilt your HEAD DOWN as if reading a phone in your lap", "pitch clearly negative, zone lap/phone"),
    (5, "Head STRAIGHT, look down with your EYES ONLY", "head pitch near 0, gaze pitch <= -25, zone lap/phone"),
    (4, "Close your EYES (head straight)", "eyes (mean) below 0.48, head pitch near 0"),
]
COLS = ("seq,arrival_ms,proc_ms,detected,presence,rms_cm,face,face_conf,eye_l,eye_r,eye_conf,yaw,pitch,roll,"
        "gaze_yaw,gaze_pitch,zone,gaze_conf,calibrating").split(",")
ZONES = ["road", "cluster", "mirror L", "mirror R", "infotainment", "lap/phone", "other", "unknown"]
DSM = ("sed 's/^calibration_ms = [0-9]*/calibration_ms = 8000/' config/lifeline.conf > /tmp/pc.conf; "
       "(./bin/dsm_ai -v -C -c /tmp/pc.conf > /tmp/pc_dsm.csv 2> /tmp/pc_dsm.log < /dev/null &); ")


def beep(freq, ms):
    """Audible cue on Windows (winsound); silent elsewhere."""
    try:
        import winsound
        winsound.Beep(freq, ms)
    except (ImportError, RuntimeError):
        pass


def clip_offsets(path):
    """Frame seq -> seconds since the first frame, from a clip file (common/lf_clip.h)."""
    data = path.read_bytes()
    pos, out = 16, {}
    while pos + 8 + 32 <= len(data):
        off, = struct.unpack_from("<Q", data, pos)
        _, _, _, seq, plen, _, _, _, _ = struct.unpack_from("<IHHIIQHHI", data, pos + 8)
        out[seq] = off / 1e9
        pos += 8 + 32 + plen
    return out


def live(cfg):
    print("Starting camrx and dsm_ai on the VM ...", flush=True)
    lf_target.ssh(cfg, "cd /data/lifeline && sh system/stop.sh >/dev/null 2>&1; rm -f /tmp/lifeline_calibration; "
                       "(./bin/camrx > /tmp/pc_camrx.log 2>&1 < /dev/null &); sleep 1; " + DSM + "sleep 2; true")
    # camsend stops by itself just after the last step (its clock starts at the connection): killing it on
    # Windows would skip the code that completes the clip file.
    total = sum(s for s, _, _ in STEPS) + 3
    CLIP.parent.mkdir(parents=True, exist_ok=True)
    cam = subprocess.Popen([sys.executable, "-u", str(REPO / "host" / "camsend.py"), "--seconds", str(total),
                            "--record", str(CLIP)], stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
    # Align the steps with the data: wait until camsend has opened the webcam and connected (opening the camera
    # takes several seconds). The first recorded frame is taken right after the connection.
    for line in cam.stdout:
        if line.startswith("camera"):
            print("  " + line.strip(), flush=True)  # which camera camsend picked (phone or laptop)
        if line.startswith("connected"):
            break
    t0 = time.monotonic()
    print("  camera connected; get ready (look straight) ...", flush=True)
    time.sleep(2)
    marks = []
    for i, (secs, prompt, _) in enumerate(STEPS, 1):
        print(f"\n  STEP {i}/{len(STEPS)}:  {prompt}", flush=True)
        beep(1000, 150)  # one beep = change position now (you may not be looking at the screen)
        start = time.monotonic()
        for left in range(secs, 0, -1):
            print(f"    {left} ", end="", flush=True)
            time.sleep(1)
        marks.append((start - t0, time.monotonic() - t0))
    print("\n\nDone. You can relax. Collecting results ...", flush=True)
    for _ in range(3):  # three beeps = finished (open your eyes)
        beep(1500, 120)
        time.sleep(0.08)
    cam.stdout.read()  # drain until camsend exits (it prints its summary)
    cam.wait(timeout=30)
    MARKS.write_text(json.dumps({"marks": marks}), encoding="utf-8")
    return lf_target.ssh(cfg, "slay -f dsm_ai camrx >/dev/null 2>&1; cat /tmp/pc_dsm.csv", capture=True).stdout, marks


def replay(cfg):
    if not CLIP.exists() or not MARKS.exists():
        sys.exit(f"no recording: run without --replay first ({CLIP})")
    marks = json.loads(MARKS.read_text(encoding="utf-8"))["marks"]
    offs = clip_offsets(CLIP)
    secs = max(offs.values()) + 3
    print(f"Replaying {CLIP.name} ({len(offs)} frames, {secs:.0f} s) through camrx -r and dsm_ai ...", flush=True)
    lf_target.scp_to(cfg, [CLIP], "/tmp")
    # dsm_ai first, so it subscribes as soon as camrx attaches; frames are aligned by seq, so a lost first
    # frame does not shift the steps.
    lf_target.ssh(cfg, "cd /data/lifeline && sh system/stop.sh >/dev/null 2>&1; slay -f dsm_ai camrx >/dev/null 2>&1; "
                       "rm -f /tmp/lifeline_calibration; " + DSM + "sleep 1; "
                       "(./bin/camrx -r /tmp/pose_check.lfc > /tmp/pc_camrx.log 2>&1 < /dev/null &); true")
    time.sleep(secs)
    return lf_target.ssh(cfg, "slay -f dsm_ai camrx >/dev/null 2>&1; cat /tmp/pc_dsm.csv", capture=True).stdout, marks


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--replay", action="store_true", help="score the last recording again (no camera needed)")
    args = ap.parse_args()
    cfg = lf_target.load_target()
    csv, marks = replay(cfg) if args.replay else live(cfg)
    rows = []
    for line in csv.splitlines():
        p = line.strip().split(",")
        if len(p) == len(COLS) and p[0].isdigit():
            rows.append(dict(zip(COLS, p)))
    if not rows:
        sys.exit("dsm_ai produced no results (is the camera covered or in use?)")
    out = REPO / "evidence" / "pose_check"
    out.mkdir(parents=True, exist_ok=True)
    (out / "latest.csv").write_text(csv, encoding="utf-8", newline="\n")

    # Frame time = its offset in the recorded clip (seconds after the connection). Skip the first second of
    # each step (you are still moving) and frames from before calibration ended.
    offs = clip_offsets(CLIP)
    print(f"\n{'step':<62} {'face':>4} {'yaw':>6} {'pitch':>6} {'gazeY':>6} {'gazeP':>6} {'eyes':>5} {'eyeC':>5}  zone")
    for (s0, s1), (_, prompt, expect) in zip(marks, STEPS):
        w = [x for x in rows if int(x["seq"]) in offs and s0 + 1.0 <= offs[int(x["seq"])] <= s1
             and x["calibrating"] == "0"]
        f = [x for x in w if x["face"] == "1"]
        if not f:
            print(f"{prompt[:60]:<62}  no face")
            continue
        m = lambda k: st.median(float(x[k]) for x in f)  # noqa: E731
        eyes = st.median(0.5 * (float(x["eye_l"]) + float(x["eye_r"])) for x in f)
        zone = max(set(x["zone"] for x in f), key=lambda z: sum(x["zone"] == z for x in f))
        print(f"{prompt[:60]:<62} {100 * len(f) // max(1, len(w)):>3}% {m('yaw'):6.1f} {m('pitch'):6.1f} "
              f"{m('gaze_yaw'):6.1f} {m('gaze_pitch'):6.1f} {eyes:5.2f} {m('eye_conf'):5.2f}  {ZONES[int(zone)]}")
        print(f"{'   expected: ' + expect:<62}")
    pm = sorted(float(x["proc_ms"]) for x in rows)
    print(f"\n{len(rows)} frames, dsm_ai processing p50 {st.median(pm):.1f} ms, max {pm[-1]:.1f} ms. "
          f"Angles are relative to an 8 s calibration during step 1. Saved evidence/pose_check/latest.csv")


if __name__ == "__main__":
    main()
