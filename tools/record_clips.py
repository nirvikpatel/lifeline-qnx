#!/usr/bin/env python3
"""Guided recording of the five Task 4.6 test clips (no VM needed: camsend --offline --record).

Run in your own PowerShell window, sitting as for the demo:
    py -3.12 tools\\record_clips.py            (all five)
    py -3.12 tools\\record_clips.py microsleep (one of them again)
Before each clip the screen explains what to do; read it, then press Enter. During the clip you do not need
to read anything, only listen:
    ONE beep    = do the action now
    TWO beeps   = back to normal (look at the screen again)
    THREE beeps = clip finished
Each clip starts with 10 s looking straight at the screen (dsm_ai calibrates on it when replayed).
Clips go to recordings/<name>.lfc (git-ignored).
"""
import subprocess
import sys
import time
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
ACT, BACK = "act", "back"
CLIPS = {  # name: (seconds, short description, action, [(t, ACT | BACK)])
    "attentive": (25, "Normal attentive driving", "(no action: look at the screen the whole time, blink normally)",
                  []),
    "owl_phone": (25, "Phone glance with the HEAD", "turn your HEAD DOWN to a phone in your lap",
                  [(10, ACT), (15, BACK)]),
    "lizard_phone": (25, "Phone glance with the EYES ONLY", "keep the head still, look down at your lap with your "
                     "EYES ONLY", [(10, ACT), (15, BACK)]),
    "microsleep": (25, "Short microsleep", "close your eyes (keep them closed until the two beeps)",
                   [(10, ACT), (11.5, BACK)]),
    "head_drop": (25, "Falling asleep", "close your eyes and let your head drop forward; stay like that until the "
                  "three beeps", [(10, ACT)]),
}


def beeps(n):
    try:
        import winsound
        for _ in range(n):
            winsound.Beep(1000 if n == 1 else 1500, 250 if n == 1 else 120)
            time.sleep(0.08)
    except (ImportError, RuntimeError):
        pass


def record(name):
    secs, title, action, events = CLIPS[name]
    out = REPO / "recordings" / f"{name}.lfc"
    print(f"\n=== {title}  ({name}, {secs} s)")
    print("    1. Press Enter, then look straight at the screen as if at the road.")
    if events:
        print(f"    2. At ONE beep: {action}.")
        if any(k == BACK for _, k in events):
            print("    3. At TWO beeps: back to looking at the screen.")
    else:
        print(f"    2. {action}")
    print("    Finished at THREE beeps.")
    input("    Read the steps, then press Enter to start ...")
    print("    recording, look at the screen ...", flush=True)
    cam = subprocess.Popen([sys.executable, "-u", str(REPO / "host" / "camsend.py"), "--offline", "--record",
                            str(out), "--seconds", str(secs)], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                           text=True)
    for line in cam.stdout:  # recording starts right after the camera is open
        if line.startswith("camera"):
            break
    t0 = time.monotonic()
    for t, kind in events:
        time.sleep(max(0.0, t0 + t - time.monotonic()))
        beeps(1 if kind == ACT else 2)
    rest = cam.stdout.read()  # camsend stops by itself after `secs`
    cam.wait()
    beeps(3)
    rec = [l.strip() for l in rest.splitlines() if "recorded" in l]
    print("    " + (rec[0] if rec else f"camsend failed:\n{rest}"))


def main():
    names = sys.argv[1:] or list(CLIPS)
    bad = [n for n in names if n not in CLIPS]
    if bad:
        sys.exit(f"unknown clip {bad}; choose from {list(CLIPS)}")
    print(__doc__.split("Before each clip")[1].split("Clips go")[0].rstrip())
    for n in names:
        record(n)
    print("\nDone. Check them with: py -3.12 tools/check_clips.py")


if __name__ == "__main__":
    main()
