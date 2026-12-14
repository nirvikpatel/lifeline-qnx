#!/usr/bin/env python3
"""Scenario runner (Requirement 12): runs scenarios from tools/scenarios/*.json on the QNX VM and checks pass
windows. For each run it writes evidence/scenarios/<name>/<run-id>/ with timing.csv, events.csv, faults.log,
the process logs and report.md, and updates evidence/scenarios/summary.md and summary.csv.

On the VM, per scenario: system/start.sh starts every process under SLM (with the scenario's vehsim
arguments); bin/lfrec records the supervisor, vehicle and vctl state every 20 ms; bin/lfinput sends scripted
driver inputs; driver-state results come either from bin/fake_ai (a scripted AI, labelled as such in the
report) or from the real camrx + dsm_ai replaying a recorded clip; faults run at their scripted times and
are stamped with bin/lfnow in the same CLOCK_MONOTONIC time base.

Usage: python tools/scenario.py [--deploy] [name ...]       (default: every scenario)
       python tools/scenario.py --list
"""
import argparse
import csv
import datetime
import json
import shlex
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lf_target  # noqa: E402

REPO = lf_target.REPO
SCEN_DIR = REPO / "tools" / "scenarios"
OUT = REPO / "evidence" / "scenarios"
REMOTE_TMP = "/tmp/lfsc"
STAGE = REPO / "build" / "qnx" / "stage"


# ---------------------------------------------------------------- remote script
def remote_script(sc):
    dur = float(sc["duration_s"])
    lines = [
        "cd /data/lifeline || exit 1",
        f"rm -rf {REMOTE_TMP}; mkdir -p {REMOTE_TMP}",
        "sh system/stop.sh >/dev/null 2>&1",
    ]
    ai = sc["ai"]
    env = "LF_NO_AI=1 " if "script" in ai else ""
    if ai.get("hog_file"):
        env += "LF_AI_ENV='LF_HOG_FILE=/tmp/lf_hog' "
        lines.append("rm -f /tmp/lf_hog")
    if sc.get("conf"):  # config overrides for this run: a copy of the shipped file, given to every process
        sed = " ".join(f"-e 's/^{k} *=.*/{k} = {v}/'" for k, v in sc["conf"].items())
        lines.append(f"sed {sed} config/lifeline.conf > {REMOTE_TMP}/lifeline.conf; chmod 644 {REMOTE_TMP}/lifeline.conf; "
                     f"chmod 755 {REMOTE_TMP}")
        env += f"LF_CONF_FILE={REMOTE_TMP}/lifeline.conf "
    lines.append(f"{env}sh system/start.sh {sc.get('vehsim', '')} > {REMOTE_TMP}/start.log 2>&1")
    if "script" in ai:
        script = "\n".join(ai["script"])
        lines.append(f"cat > {REMOTE_TMP}/ai.txt <<'EOF'\n{script}\nEOF")
    # FIFO 41: above the CPU hog (40) so the recorder keeps sampling during overload faults, below the
    # safety path (45-60) so it never delays it.
    lines.append(f"bin/lfrec -p 41 -o {REMOTE_TMP}/run -d {dur + 1:.1f} &")
    lines.append(f"bin/lfnow start > {REMOTE_TMP}/faults.log")
    lines.append(f"on -p 10f bin/lfinput -d {dur:.1f} {sc.get('inputs', '')} > {REMOTE_TMP}/input.log 2>&1 &")
    if "script" in ai:
        lines.append(f"on -p 18f bin/fake_ai -s {REMOTE_TMP}/ai.txt -d {dur:.1f} > {REMOTE_TMP}/ai.log 2>&1 &")
    elif "clip" in ai:
        # the real AI: restart camrx in replay mode (SLM keeps the component; replay replaces the network input)
        lines.append("slay -f camrx; sleep 0.5")
        lines.append(f"bin/lfnow clip >> {REMOTE_TMP}/faults.log")  # anchor 'clip:<s>' (replay starts +100 ms)
        lines.append(f"on -u 1105 -p 22f bin/camrx -r {shlex.quote(ai['clip'])} > {REMOTE_TMP}/camrx.log 2>&1 &")
    for f in sc.get("faults", []):
        cmd = f["cmd"]
        lines.append(f"( sleep {float(f['t']):.2f}; bin/lfnow {shlex.quote(f['label'])} >> {REMOTE_TMP}/faults.log; "
                     f"pidin -F '%N %a' > {REMOTE_TMP}/pids_before_{f['label']}.txt; "
                     f"{cmd} >> {REMOTE_TMP}/faults.log 2>&1 ) &")
    if sc.get("trace"):
        tr = sc["trace"]
        # FIFO 42: above the CPU hog (40) so the logger keeps up, below the safety path (45-60).
        lines.append(f"( sleep {float(tr['t']):.2f}; on -p 42f tracelogger -s {int(tr['seconds'])} -F1 -F2 -S 32M "
                     f"-f {REMOTE_TMP}/trace.kev > {REMOTE_TMP}/tracelogger.log 2>&1; "
                     f"sdp/traceprinter -f {REMOTE_TMP}/trace.kev > {REMOTE_TMP}/trace_print.txt 2>&1 ) &")
    lines.append(f"sleep {dur + 1.5:.1f}")
    if sc.get("trace"):
        lines.append(f"while pidin -F '%N' | grep -q -e tracelogger -e traceprinter; do sleep 1; done")
    lines.append(f"pidin -F '%N %a %U' > {REMOTE_TMP}/pids_end.txt")
    lines.append(f"cp /tmp/lifeline_*.log {REMOTE_TMP}/ 2>/dev/null")
    lines.append("sh system/stop.sh >/dev/null 2>&1")
    lines.append(f"ls {REMOTE_TMP}")
    return "\n".join(lines) + "\n"


# ---------------------------------------------------------------- evaluation
class Run:
    def __init__(self, d):
        self.dir = d
        with open(d / "run_timing.csv", newline="") as f:
            self.rows = list(csv.DictReader(f))
        with open(d / "run_events.csv", newline="") as f:
            self.events = list(csv.DictReader(f))
        self.faults = {}
        self.fault_text = (d / "faults.log").read_text(errors="replace")
        for line in self.fault_text.splitlines():
            p = line.split()
            if len(p) >= 3 and p[0] == "FAULT":
                self.faults[p[2]] = int(p[1])
        self.t0 = self.faults.get("start", int(self.rows[0]["t_ms"]))
        self.ai_t0 = None
        ai_log = d / "ai.log"
        if ai_log.exists():
            for line in ai_log.read_text(errors="replace").splitlines():
                if line.startswith("fake_ai start "):
                    self.ai_t0 = int(line.split()[2])

    def anchor(self, a):
        """'t:5' = 5 s after start; 'fault:<label>'; 'event:<name>' (first); 'state:<STATE>' (first entry)."""
        kind, _, v = a.partition(":")
        if kind == "t":
            return self.t0 + float(v) * 1000
        if kind == "ai":  # time in the scripted-AI timeline (frame arrival times start at fake_ai's start)
            return None if self.ai_t0 is None else self.ai_t0 + float(v) * 1000
        if kind == "clip":  # time in the replayed clip (camrx -r starts the first frame 100 ms after launch)
            c = self.faults.get("clip")
            return None if c is None else c + 100 + float(v) * 1000
        if kind == "fault":
            return self.faults.get(v)
        if kind == "event":
            e = self.first_event(v)
            return e
        if kind == "state":
            return self.first_state(v)
        raise ValueError(a)

    def first_event(self, name, after=0):
        for e in self.events:
            if (e["event"] == name or (e["event"] == "state" and e["detail"] == name)) and int(e["t_ms"]) >= after:
                return int(e["t_ms"])
        return None

    def first_state(self, st, after=0):
        for r in self.rows:
            if r["state"] == st and int(r["t_ms"]) >= after:
                return int(r["t_ms"])
        return None

    def window(self, a, b):
        return [r for r in self.rows if a <= int(r["t_ms"]) <= b]


def fmt_s(ms):
    return "n/a" if ms is None else f"{ms / 1000:.3f} s"


def evaluate(run, check):
    t = check["type"]
    if t == "event_after":
        base = run.anchor(check["from"])
        if base is None:
            return False, f"anchor {check['from']} not found"
        ev = run.first_event(check["event"], base)
        if ev is None:
            return False, f"{check['event']} never happened after {check['from']}"
        d = (ev - base) / 1000
        ok = check.get("min_s", -1e9) <= d <= check.get("max_s", 1e9)
        return ok, f"{check['event']} {d:.3f} s after {check['from']} (window {check.get('min_s', '-')}..{check.get('max_s', '-')} s)"
    if t == "no_event":
        bad = [e for e in run.events if e["event"] in check["events"] or e["detail"] in check["events"]]
        return not bad, "none of " + ", ".join(check["events"]) if not bad else f"{len(bad)} unexpected: " + \
            ", ".join(sorted({e['event'] + ('/' + e['detail'] if e['detail'] else '') for e in bad}))
    if t == "state_at_end":
        last = run.rows[-1]["state"]
        return last in check["states"], f"final state {last} (expected {'/'.join(check['states'])})"
    if t == "standstill":
        r = run.rows[-1]
        ok = float(r["speed_kmh"]) < 0.5 and r["hazards"] == "1" and r["brake_hold"] == "1"
        return ok, f"final speed {r['speed_kmh']} km/h, hazards {r['hazards']}, brake hold {r['brake_hold']}, doors {r['doors']}"
    if t == "max_lane_offset":
        rows = [r for r in run.rows if r["vctl_phase"] in ("2", "3") or r["source"] == "2"]
        if not rows:
            return False, "no EF rows"
        m = max(abs(float(r["lane_offset_m"])) for r in rows)
        return m <= check["max_m"], f"max abs lane offset during the stop {m:.3f} m (limit {check['max_m']} m)"
    if t == "ef_lateral":  # where the EF left the car: on the region's hard shoulder, or in lane
        rows = [r for r in run.rows if r["vctl_phase"] in ("2", "3") or r["source"] == "2"]
        if not rows:
            return False, "no EF rows"
        reg = REGIONS[check.get("region", "eu")]
        target = 0.0 if check.get("expect") == "in_lane" else reg["side"] * (reg["lane"] / 2 + reg["shoulder"] / 2)
        final = float(rows[-1]["lane_offset_m"])
        offs = [float(r["lane_offset_m"]) for r in rows]
        beyond = max((target - o) if target < 0 else (o - target) for o in offs) if target else max(abs(o) for o in offs)
        ok = abs(final - target) <= check.get("tol_m", 0.3) and beyond <= check.get("max_beyond_m", 0.3)
        where = "in lane" if target == 0 else f"on the hard shoulder ({check.get('region', 'eu').upper()})"
        return ok, (f"stopped {where}: final offset {final:.2f} m (target {target:.2f} m ± {check.get('tol_m', 0.3)}), "
                    f"max {'beyond target' if target else 'offset'} {beyond:.2f} m")
    if t == "max_decel":
        rows = [r for r in run.rows if r["vctl_phase"] in ("2", "3") or r["source"] == "2"]
        m = min((float(r["accel"]) for r in rows), default=0.0)
        return -m <= check["max_mps2"] + 0.05, f"max deceleration during the stop {-m:.2f} m/s^2 (limit {check['max_mps2']})"
    if t == "vctl_misses":
        vals = [int(r["vctl_misses"]) for r in run.rows if r["vctl_ok"] == "1"]
        cyc = [int(r["vctl_cycles"]) for r in run.rows if r["vctl_ok"] == "1"]
        if not vals:
            return False, "no vctl status"
        # a restarted vctl starts counting from 0: sum the maxima of each segment
        misses = seg_sum(vals)
        cycles = seg_sum(cyc)
        late = [int(r["vctl_last_late_us"]) for r in run.rows if r["vctl_ok"] == "1"]
        return misses <= check.get("max", 0), f"{misses} deadline misses in {cycles} cycles (sampled lateness max {max(late) / 1000:.2f} ms)"
    if t == "source_change":
        base = run.anchor(check["from"])
        if base is None:
            return False, f"anchor {check['from']} not found"
        for r in run.rows:
            if int(r["t_ms"]) >= base and r["source"] == str(check["source"]):
                d = int(r["t_ms"]) - base
                return d <= check["max_ms"], f"command source {check['source']} {d} ms after {check['from']} (limit {check['max_ms']} ms, 20 ms sampling)"
        return False, f"command source never became {check['source']}"
    if t == "avail_after":
        base = run.anchor(check["from"])
        if base is None:
            return False, f"anchor {check['from']} not found"
        for r in run.rows:
            if int(r["t_ms"]) >= base and r["avail"] == str(check["avail"]):
                d = int(r["t_ms"]) - base
                ok = check.get("min_ms", -1e9) <= d <= check["max_ms"]
                return ok, f"availability {check['avail']} {d} ms after {check['from']} (limit {check['max_ms']} ms, 20 ms sampling)"
        return False, f"availability never became {check['avail']}"
    if t == "ecall_ack":
        log = (run.dir / "lifeline_ecall.log")
        text = log.read_text(errors="replace") if log.exists() else ""
        acks = [l for l in text.splitlines() if "acknowledged" in l]
        if not acks:
            fails = [l for l in text.splitlines() if "attempt" in l]
            return False, "no acknowledged record" + (f" ({len(fails)} failed attempts: {fails[-1].split('failed after')[-1].strip()})" if fails else "")
        ms = float(acks[0].split("(")[1].split(" ms")[0])
        return ms <= check.get("max_ms", 1e9), f"record acknowledged {ms:.0f} ms after the standstill notification (limit {check.get('max_ms')} ms)"
    if t == "restarted":
        before = run.dir / f"pids_before_{check['fault']}.txt"
        def pid(path):
            for l in path.read_text(errors="replace").splitlines():
                p = l.split()
                if p and p[0].endswith(check["process"]):
                    return p[1]
            return None
        p0, p1 = (pid(before) if before.exists() else None), pid(run.dir / "pids_end.txt")
        ok = p0 is not None and p1 is not None and p0 != p1
        return ok, f"{check['process']} pid {p0} before the fault, {p1} at the end ({'restarted by SLM' if ok else 'not restarted'})"
    if t == "max_sample_gap":  # the recording itself is continuous (no blind interval during a fault)
        ts_ = [int(r["t_ms"]) for r in run.rows]
        g = max((b - a for a, b in zip(ts_, ts_[1:])), default=0)
        return g <= check["max_ms"], f"largest gap between 20 ms samples {g} ms over {len(ts_)} samples (limit {check['max_ms']} ms)"
    if t == "fault_output":
        ok = check["text"] in run.fault_text
        return ok, f"fault output {'contains' if ok else 'lacks'} '{check['text']}'"
    raise ValueError(f"unknown check {t}")


def seg_sum(vals):
    total, peak, prev = 0, 0, None
    for v in vals:
        if prev is not None and v < prev:  # counter restarted
            total += peak
            peak = 0
        peak = max(peak, v)
        prev = v
    return total + peak


def environment():
    return ("QNX OS 8.0 x86_64 VM (VMware Workstation Pro, 2 vCPU, 4 GB) on Windows 11 Home, "
            "Dell Latitude 3480 (i5-7200U); power plan High performance; VMware priority high")


def write_report(sc, run, results, run_id):
    ok = all(r[1] for r in results)
    ai = sc["ai"]
    lines = [
        f"# Scenario {sc['name']}: {'PASS' if ok else 'FAIL'}",
        "",
        f"Run {run_id}. {sc['description']}",
        "",
        f"- Requirements: {', '.join(sc.get('requirements', []))}",
        f"- Driver-state input: {'scripted AI results (bin/fake_ai, not the camera AI)' if 'script' in ai else 'recorded clip through camrx + dsm_ai: ' + ai.get('clip', '')}",
        f"- vehsim: `{sc.get('vehsim', '')}`, driver inputs: `{sc.get('inputs', '') or 'none'}`, duration {sc['duration_s']} s",
        f"- Faults: " + ("; ".join(f"t={f['t']} s {f['label']}: `{f['cmd']}`" for f in sc.get("faults", [])) or "none"),
        f"- Environment: {environment()}",
        "",
        "| Check | Result | Measured |",
        "|---|---|---|",
    ]
    for name, good, msg in results:
        lines.append(f"| {name} | {'pass' if good else '**FAIL**'} | {msg} |")
    lines += ["", "## Supervisor events (ms after start)", "", "| t | event | detail | value |", "|---|---|---|---|"]
    for e in run.events:
        lines.append(f"| {(int(e['t_ms']) - run.t0) / 1000:.3f} | {e['event']} | {e['detail']} | {e['value']} |")
    (run.dir / "report.md").write_text("\n".join(lines) + "\n", encoding="utf-8")
    return ok


def update_summary():
    rows = []
    for d in sorted(OUT.glob("*/latest.txt")):
        run_id = d.read_text().strip()
        rep = d.parent / run_id / "report.md"
        if not rep.exists():
            continue
        head = rep.read_text(encoding="utf-8").splitlines()[0]
        verdict = head.rsplit(":", 1)[1].strip()
        checks = [l for l in rep.read_text(encoding="utf-8").splitlines() if l.startswith("| ") and "|---" not in l
                  and not l.startswith("| Check") and not l.startswith("| t ")]
        key = [l.split("|")[3].strip() for l in checks[:3]]
        rows.append((d.parent.name, verdict, run_id, key))
    md = ["# Scenario summary", "", f"Generated by tools/scenario.py. Environment: {environment()}.", "",
          "| Scenario | Result | Run | Key measurements |", "|---|---|---|---|"]
    for name, verdict, run_id, key in rows:
        md.append(f"| [{name}]({name}/{run_id}/report.md) | {verdict} | {run_id} | {'; '.join(key)} |")
    (OUT / "summary.md").write_text("\n".join(md) + "\n", encoding="utf-8")
    with open(OUT / "summary.csv", "w", newline="", encoding="utf-8") as f:
        w = csv.writer(f)
        w.writerow(["scenario", "result", "run_id", "key_measurements"])
        for name, verdict, run_id, key in rows:
            w.writerow([name, verdict, run_id, " | ".join(key)])


# Same road profiles as common/lf_conf.c (lane and shoulder widths in m, shoulder side: -1 right, +1 left).
REGIONS = {"eu": {"lane": 3.50, "shoulder": 2.50, "side": -1}, "us": {"lane": 3.66, "shoulder": 3.05, "side": -1},
           "uk": {"lane": 3.65, "shoulder": 3.30, "side": +1}}

CLIP_HDR = struct.Struct("<8sII")      # struct lf_clip_file_hdr
FRAME_HDR = struct.Struct("<IHHIIQHHI")  # struct lf_frame_hdr


def concat_clips(names, out):
    """Join recorded clips (recordings/<name>.lfc) into one, with continuous times and frame numbers: a
    scenario with the real camera AI needs the 30 s calibration of a forward-looking clip first."""
    frames, t_base, seq = [], 0, 0
    for name in names:
        data = (REPO / "recordings" / f"{name}.lfc").read_bytes()
        magic, ver, _ = CLIP_HDR.unpack_from(data)
        if magic != b"LFCLIP1\n":
            sys.exit(f"recordings/{name}.lfc is not a clip")
        pos, last, period = CLIP_HDR.size, 0, 66_666_667
        while pos + 8 + FRAME_HDR.size <= len(data):
            off, = struct.unpack_from("<Q", data, pos)
            h = list(FRAME_HDR.unpack_from(data, pos + 8))
            payload = data[pos + 8 + FRAME_HDR.size: pos + 8 + FRAME_HDR.size + h[4]]
            pos += 8 + FRAME_HDR.size + h[4]
            if off > last:
                period = off - last
            last = off
            h[3] = seq
            seq += 1
            frames.append(struct.pack("<Q", t_base + off) + FRAME_HDR.pack(*h) + payload)
        t_base += last + period
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(CLIP_HDR.pack(b"LFCLIP1\n", 1, len(frames)) + b"".join(frames))
    return t_base / 1e9


def run_scenario(cfg, sc):
    run_id = datetime.datetime.now().strftime("%Y%m%d-%H%M%S")
    d = OUT / sc["name"] / run_id
    d.mkdir(parents=True, exist_ok=True)
    if "clips" in sc["ai"]:  # real camera AI on recorded clips (recordings/ is local only: build and upload)
        local = REPO / "build" / "clips" / f"{sc['name']}.lfc"
        secs = concat_clips(sc["ai"]["clips"], local)
        lf_target.ssh(cfg, "mkdir -p /tmp/lfclips && chmod 755 /tmp/lfclips", retries=1)
        lf_target.scp_to(cfg, [local], "/tmp/lfclips")
        lf_target.ssh(cfg, f"chmod 644 /tmp/lfclips/{local.name}", retries=1)
        sc["ai"]["clip"] = f"/tmp/lfclips/{local.name}"
        print(f"   clip {' + '.join(sc['ai']['clips'])} ({secs:.1f} s) -> {sc['ai']['clip']}", flush=True)
    script = remote_script(sc)
    (d / "run.sh").write_text(script, encoding="utf-8", newline="\n")
    print(f"== {sc['name']} ({sc['duration_s']} s)", flush=True)
    # Detached from the ssh session: CPU-overload faults starve sshd and io-sock (both below the hog).
    stdout = lf_target.run_detached(cfg, script, float(sc["duration_s"]) + 4, "lf_scenario")
    files = [f for f in stdout.split() if f.endswith((".csv", ".log", ".txt", ".kev"))]
    if not files:
        print(stdout)
        sys.exit("scenario produced no files")
    lf_target.scp_from(cfg, [f"{REMOTE_TMP}/{f}" for f in files], d)
    if (d / "trace_print.txt").exists():
        import subprocess
        subprocess.run([sys.executable, str(REPO / "tools" / "trace_summary.py"), str(d / "trace_print.txt"),
                        "-o", str(d / "trace_summary.md")], capture_output=True, text=True)
    run = Run(d)
    results = []
    for c in sc["checks"]:
        try:
            good, msg = evaluate(run, c)
        except (ValueError, KeyError, IndexError) as e:
            good, msg = False, f"check error: {e}"
        results.append((c.get("name", c["type"]), good, msg))
        print(f"   {'pass' if good else 'FAIL'}  {c.get('name', c['type'])}: {msg}")
    ok = write_report(sc, run, results, run_id)
    (OUT / sc["name"] / "latest.txt").write_text(run_id, encoding="utf-8")
    print(f"   {sc['name']}: {'PASS' if ok else 'FAIL'} -> {d.relative_to(REPO)}/report.md")
    return ok


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--deploy", action="store_true", help="deploy the build stage first")
    ap.add_argument("--list", action="store_true")
    ap.add_argument("--scripted-only", action="store_true", help="skip the camera scenarios (cam_*)")
    ap.add_argument("names", nargs="*")
    args = ap.parse_args()
    scen = {p.stem: json.loads(p.read_text(encoding="utf-8-sig")) for p in sorted(SCEN_DIR.glob("*.json"))}
    for k, v in scen.items():
        v["name"] = k
    if args.list:
        for k, v in scen.items():
            print(f"{k:28} {v['description']}")
        return
    names = args.names or list(scen)
    # Camera scenarios replay recordings/<clip>.lfc, which hold a real face and are not in the repository.
    # Without them, run the scripted scenarios and say which ones were skipped (the committed evidence has them).
    missing = {n for n in names if "clips" in scen[n]["ai"]
               and not all((REPO / "recordings" / f"{c}.lfc").exists() for c in scen[n]["ai"]["clips"])}
    if args.scripted_only:
        missing |= {n for n in names if "clips" in scen[n]["ai"]}
    if missing:
        print(f"skipping {len(missing)} camera scenario(s) without local recordings: {', '.join(sorted(missing))}\n"
              f"  (record your own with tools/record_clips.py; committed results: evidence/scenarios/)", flush=True)
        names = [n for n in names if n not in missing]
    cfg = lf_target.load_target()
    if args.deploy:
        lf_target.ssh(cfg, "sh /data/lifeline/system/stop.sh >/dev/null 2>&1; true")
        lf_target.scp_to(cfg, sorted(STAGE.iterdir()), cfg["LF_REMOTE_DIR"])
        lf_target.ssh(cfg, "cd /data/lifeline && chmod -R a+x bin tests tools sdp system 2>/dev/null; true")
    results = {n: run_scenario(cfg, scen[n]) for n in names}
    update_summary()
    print(f"{sum(results.values())}/{len(results)} scenarios passed; summary: evidence/scenarios/summary.md")
    sys.exit(0 if all(results.values()) else 1)


if __name__ == "__main__":
    main()
