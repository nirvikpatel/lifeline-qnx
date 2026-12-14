#!/usr/bin/env python3
"""Task 4.6: replay the clips recorded by tools/record_clips.py through camrx -r and dsm_ai on the VM and
summarise what dsm_ai reported in each phase (before the action, during it, after it).

    py -3.12 tools\\check_clips.py              (all clips in recordings/)
    py -3.12 tools\\check_clips.py microsleep   (one clip)
Per-frame results are saved to evidence/clips/<name>.csv. Calibration is shortened to 8 s (the clips start
with 10 s looking forward); everything else uses config/lifeline.conf.
"""
import statistics as st
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lf_target  # noqa: E402
from pose_check import COLS, ZONES, clip_offsets  # noqa: E402
from record_clips import ACT, BACK, CLIPS  # noqa: E402

REPO = lf_target.REPO
EYE_CLOSED_MAX = 0.48  # config/lifeline.conf eye_closed_max


def run(cfg, clip):
    offs = clip_offsets(clip)
    lf_target.scp_to(cfg, [clip], "/tmp")
    # dsm_ai first so it subscribes as soon as camrx attaches; frames are matched to the clip by seq.
    lf_target.ssh(cfg, "cd /data/lifeline && sh system/stop.sh >/dev/null 2>&1; slay -f dsm_ai camrx >/dev/null 2>&1; "
                       "rm -f /tmp/lifeline_calibration; "
                       "sed 's/^calibration_ms = [0-9]*/calibration_ms = 8000/' config/lifeline.conf > /tmp/cc.conf; "
                       "(./bin/dsm_ai -v -C -c /tmp/cc.conf > /tmp/cc_dsm.csv 2> /tmp/cc_dsm.log < /dev/null &); "
                       f"sleep 1; (./bin/camrx -r /tmp/{clip.name} > /tmp/cc_camrx.log 2>&1 < /dev/null &); true")
    time.sleep(max(offs.values()) + 3)
    csv = lf_target.ssh(cfg, "slay -f dsm_ai camrx >/dev/null 2>&1; cat /tmp/cc_dsm.csv", capture=True).stdout
    rows = []
    for line in csv.splitlines():
        p = line.strip().split(",")
        if len(p) == len(COLS) and p[0].isdigit() and int(p[0]) in offs:
            r = dict(zip(COLS, p))
            r["t"] = offs[int(p[0])]
            rows.append(r)
    return csv, rows


def closed_runs(rows):
    """Longest run of frames with mean eye openness below the threshold (s) and when it started."""
    best, start, best_start = 0.0, None, None
    for r in rows:
        closed = r["face"] == "1" and 0.5 * (float(r["eye_l"]) + float(r["eye_r"])) < EYE_CLOSED_MAX
        if closed and start is None:
            start = r["t"]
        if not closed and start is not None:
            if r["t"] - start > best:
                best, best_start = r["t"] - start, start
            start = None
    if start is not None and rows[-1]["t"] - start > best:
        best, best_start = rows[-1]["t"] - start, start
    return best, best_start


def summary(label, w):
    if not w:
        return f"    {label:<22} no frames"
    f = [x for x in w if x["face"] == "1"]
    if not f:
        return f"    {label:<22} {len(w):3d} frames, no face"
    m = lambda k: st.median(float(x[k]) for x in f)  # noqa: E731
    eyes = st.median(0.5 * (float(x["eye_l"]) + float(x["eye_r"])) for x in f)
    zones = {}
    for x in f:
        zones[ZONES[int(x["zone"])]] = zones.get(ZONES[int(x["zone"])], 0) + 1
    zs = ", ".join(f"{z} {100 * n // len(f)}%" for z, n in sorted(zones.items(), key=lambda kv: -kv[1]))
    return (f"    {label:<22} face {100 * len(f) // len(w):3d}%  yaw {m('yaw'):6.1f}  pitch {m('pitch'):6.1f}  "
            f"gaze {m('gaze_yaw'):6.1f}/{m('gaze_pitch'):6.1f}  eyes {eyes:4.2f}  conf {m('gaze_conf'):4.2f}  {zs}")


def main():
    names = sys.argv[1:] or [n for n in CLIPS if (REPO / "recordings" / f"{n}.lfc").exists()]
    cfg = lf_target.load_target()
    out = REPO / "evidence" / "clips"
    out.mkdir(parents=True, exist_ok=True)
    for name in names:
        clip = REPO / "recordings" / f"{name}.lfc"
        if name not in CLIPS or not clip.exists():
            sys.exit(f"no clip {clip}")
        secs, title, action, events = CLIPS[name]
        print(f"\n=== {name}: {title}", flush=True)
        csv, rows = run(cfg, clip)
        (out / f"{name}.csv").write_text(csv, encoding="utf-8", newline="\n")
        if not rows:
            print("    dsm_ai produced no results")
            continue
        cal = [r for r in rows if r["calibrating"] == "0"]
        print(f"    {len(rows)} frames, calibrated from {cal[0]['t']:.1f} s" if cal else "    never calibrated")
        # Phases: before the action, the action (minus 0.5 s of movement at each end), after it.
        t_act = next((t for t, k in events if k == ACT), None)
        t_back = next((t for t, k in events if k == BACK), None)
        end = rows[-1]["t"]
        phases = [("forward (8-10 s)", 8.0, t_act or end)]
        if t_act is not None:
            phases.append((f"action ({t_act:g}-{t_back or end:.0f} s)", t_act + 0.5, (t_back or end) - 0.0))
        if t_back is not None:
            phases.append((f"after ({t_back:g} s-end)", t_back + 1.0, end))
        for label, a, b in phases:
            print(summary(label, [r for r in rows if a <= r["t"] <= b]), flush=True)
        longest, at = closed_runs([r for r in rows if r["t"] >= 8.0])
        print(f"    longest eyes-closed run after calibration: {longest:.2f} s"
              + (f" starting at {at:.1f} s" if at is not None else ""))
    print(f"\nPer-frame results: evidence/clips/<name>.csv")


if __name__ == "__main__":
    main()
