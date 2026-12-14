#!/usr/bin/env python3
"""Go/no-go G2 run: start camrx_probe on the VM, stream from host/camsend.py, collect both summaries,
io-sock CPU time and the per-frame arrival CSV into evidence/g2/.

Usage: python tools/g2_run.py --format rgb|jpeg [--seconds 300] [--synthetic] [--tag name]
Requires bin/camrx_probe deployed (python tools/deploy.py).
"""
import argparse
import re
import subprocess
import sys
import time
from datetime import datetime
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lf_target  # noqa: E402

OUT = lf_target.REPO / "evidence" / "g2"


def pidin_seconds(s):
    """pidin times: '32.469', '1m45s', '2h03m' style values -> seconds."""
    m = re.fullmatch(r"(?:(\d+)h)?(?:(\d+)m)?(?:([\d.]+)s?)?", s)
    if not m or not any(m.groups()):
        sys.exit(f"cannot parse pidin time {s!r}")
    h, mi, sec = m.groups()
    return int(h or 0) * 3600 + int(mi or 0) * 60 + float(sec or 0)


def io_sock_cpu(cfg):
    r = lf_target.ssh(cfg, "pidin -p io-sock times", capture=True)
    for line in r.stdout.splitlines():
        f = line.split()
        if len(f) >= 8 and f[1].endswith("io-sock"):
            return pidin_seconds(f[-4]) + pidin_seconds(f[-3])  # utime + stime
    sys.exit("io-sock not found in pidin output")


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--format", choices=("rgb", "jpeg"), required=True)
    ap.add_argument("--seconds", type=float, default=300)
    ap.add_argument("--synthetic", action="store_true")
    ap.add_argument("--tag", default="")
    args = ap.parse_args()

    cfg = lf_target.load_target()
    remote = cfg["LF_REMOTE_DIR"]
    csv_remote = f"/tmp/g2_{args.format}.csv"
    name = f"g2_{args.format}{('_' + args.tag) if args.tag else ''}"
    OUT.mkdir(parents=True, exist_ok=True)

    lf_target.ssh(cfg, "slay -f camrx_probe >/dev/null 2>&1; true")
    cpu0 = io_sock_cpu(cfg)
    decode = "-d " if args.format == "jpeg" else ""
    rx = subprocess.Popen(
        ["ssh"] + lf_target._base_opts(cfg) + [lf_target.dest(cfg),
                                               f"cd {remote} && ./bin/camrx_probe {decode}-o {csv_remote}"],
        stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    first = rx.stdout.readline()
    if "listening" not in first:
        rx.kill()
        sys.exit(f"camrx_probe did not start: {first.strip()}")
    print("camrx:", first.strip())

    cmd = [sys.executable, str(lf_target.REPO / "host" / "camsend.py"), "--format", args.format,
           "--seconds", str(args.seconds)] + (["--synthetic"] if args.synthetic else [])
    started = datetime.now().isoformat(timespec="seconds")
    snd = subprocess.run(cmd, capture_output=True, text=True)
    print(snd.stdout, end="")
    if snd.returncode != 0:
        print(snd.stderr, file=sys.stderr)
    try:
        rx_out, _ = rx.communicate(timeout=30)
    except subprocess.TimeoutExpired:
        rx.kill()
        rx_out, _ = rx.communicate()
    cpu1 = io_sock_cpu(cfg)
    summary = [first.rstrip()] + [l for l in rx_out.splitlines() if l.startswith(("summary", "header", "recv"))]
    per_sec = [l for l in rx_out.splitlines() if l.startswith("t=")]
    io_line = f"io-sock cpu {cpu1 - cpu0:.2f} s during the run = {100 * (cpu1 - cpu0) / args.seconds:.1f}% of one core"
    print("\n".join(summary))
    print(io_line)

    csv = lf_target.ssh(cfg, f"cat {csv_remote} && rm -f {csv_remote}", capture=True, timeout=60).stdout
    (OUT / f"{name}.csv").write_text(csv, encoding="utf-8", newline="\n")
    text = [f"# G2 {args.format.upper()} run, started {started}, {args.seconds:.0f} s, "
            f"{'synthetic pattern' if args.synthetic else 'webcam'}",
            f"# command: {' '.join(Path(c).name if i < 2 else c for i, c in enumerate(cmd))}",
            "", "## camsend (Windows)", snd.stdout.rstrip(), "", "## camrx_probe (QNX)"] + summary + [io_line, "",
            "## camrx per-second lines"] + per_sec
    (OUT / f"{name}.txt").write_text("\n".join(text) + "\n", encoding="utf-8", newline="\n")
    print(f"wrote evidence/g2/{name}.txt and .csv")
    m = re.search(r"stalls >200 ms (\d+)", rx_out)
    f = re.search(r"fps ([\d.]+), ", rx_out)
    ok = m is not None and f is not None and int(m.group(1)) == 0 and float(f.group(1)) >= 14.5
    print("G2 run:", "PASS" if ok else "FAIL")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
