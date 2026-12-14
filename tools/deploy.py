#!/usr/bin/env python3
"""Copy a staging folder to the QNX VM and optionally run a command there.

Examples:
  python tools/deploy.py                         # copy build/qnx/stage/* to /data/lifeline
  python tools/deploy.py --run "bin/hello"       # copy, then run (cwd = remote dir)
  python tools/deploy.py --no-copy --run "pidin" # only run a command
  python tools/deploy.py --clean                 # delete the remote dir first
"""
import argparse
import shlex
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lf_target  # noqa: E402

DEFAULT_STAGE = lf_target.REPO / "build" / "qnx" / "stage"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--stage", type=Path, default=DEFAULT_STAGE, help="local folder to copy (its contents)")
    ap.add_argument("--remote-dir", help="remote folder (default LF_REMOTE_DIR)")
    ap.add_argument("--clean", action="store_true", help="remove the remote folder before copying")
    ap.add_argument("--stop", action="store_true", help="run system/stop.sh on the VM before copying")
    ap.add_argument("--no-copy", action="store_true", help="do not copy, only run --run")
    ap.add_argument("--run", help="shell command to run on the VM after copying (cwd = remote folder)")
    args = ap.parse_args()

    cfg = lf_target.load_target()
    remote = args.remote_dir or cfg["LF_REMOTE_DIR"]
    if not remote.startswith("/") or remote in ("/", "/data", "/tmp"):
        sys.exit(f"refusing unsafe remote dir: {remote}")
    q = shlex.quote(remote)

    if not args.no_copy:
        stage = args.stage.resolve()
        entries = sorted(stage.iterdir()) if stage.is_dir() else []
        if not entries:
            sys.exit(f"nothing to deploy in {stage} (build and install first)")
        if args.stop:  # running binaries cannot be overwritten ("Resource busy")
            lf_target.ssh(cfg, f"[ -f {q}/system/stop.sh ] && sh {q}/system/stop.sh >/dev/null 2>&1; true")
        if args.clean:
            lf_target.ssh(cfg, f"rm -rf {q}")
        lf_target.ssh(cfg, f"mkdir -p {q}")
        lf_target.scp_to(cfg, entries, remote)
        # Files copied from Windows have no execute bit.
        lf_target.ssh(cfg, f"cd {q} && for d in bin tests tools sdp system; do [ -d $d ] && chmod -R a+x $d; done; true")
        print(f"deployed {len(entries)} item(s) from {stage} to {cfg['LF_TARGET']}:{remote}")

    if args.run:
        # No retry: the command may not be safe to run twice.
        result = lf_target.ssh(cfg, f"cd {q} && {args.run}", check=False, retries=0)
        sys.exit(result.returncode)


if __name__ == "__main__":
    main()
