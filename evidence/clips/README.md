# Task 4.6: recorded clips through dsm_ai (2026-12-07)

Five 25 s clips recorded with `tools/record_clips.py` (phone camera through LiteCam, un-mirrored, 640x480 JPEG,
15 fps), replayed on the QNX VM with `camrx -r` into `dsm_ai -v` by `py -3.12 tools/check_clips.py`.
Each clip starts with 10 s looking forward; calibration shortened to 8 s for the replay. Medians per phase,
first 0.5 s of the action skipped (head still moving). Per-frame results: `<name>.csv`.
The clips themselves are in `recordings/` (git-ignored: they show the developer's face).

| Clip | Phase | head yaw / pitch | gaze yaw / pitch | eyes | main zone | Verdict |
|---|---|---|---|---|---|---|
| attentive | 8-25 s | -0.9 / 0.9 | -0.7 / 0.1 | 0.94 | road 98% | ok; longest closure 0.08 s (blink) |
| owl_phone | head down 10-15 s | 2.7 / -38.8 | 2.7 / -38.8 | 0.22 | lap/phone 95% | ok; after: road 93% |
| lizard_phone | eyes down 10-15 s | 0.1 / 0.1 | 3.6 / -50.7 | 0.58 | lap/phone 98% | ok; head pitch stays ~0 |
| microsleep | eyes closed 10 s | -2.5 / 2.2 | head only | 0.07 | road | ok; closure 2.74 s (> 1 s microsleep, < 3 s sleep) |
| head_drop | eyes closed, head down 10-24 s | 0.9 / -22.6 | head only | 0.28 | cluster 93% | ok; closure 13.9 s (sleep, then unresponsive at 6 s) |

Supervisor view (closure timer recomputed from the CSV with the `sup_core.c` rules: only frames with
face_conf >= 0.6 and eye_conf >= 0.5 count): attentive 0.14 s, owl_phone 0.48 s, lizard_phone 0.14 s,
microsleep 2.77 s, head_drop 13.86 s. In owl_phone the lids look closed when the head is down, but eye
confidence falls with head pitch (`measure_eyes`), so no false microsleep is raised; the glance is
caught by the gaze timer as lap/phone instead.
