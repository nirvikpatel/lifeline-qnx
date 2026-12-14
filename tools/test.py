#!/usr/bin/env python3
"""Deploy the build stage to the QNX VM, run every unit test in tests/ there, and report pass/fail.

Each test prints "lf_test: <name> <checks> checks <failures> failures" as its last line (tests/lf_test.h).
Usage: python tools/test.py [--no-deploy] [name ...]     (names default to every file in stage/tests)
Exit status 0 only if every test passed.
"""
import argparse
import re
import shlex
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lf_target  # noqa: E402

STAGE = lf_target.REPO / "build" / "qnx" / "stage"
RESULT = re.compile(r"^lf_test: (\S+) (\d+) checks (\d+) failures$", re.M)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--no-deploy", action="store_true")
    ap.add_argument("--timeout", type=int, default=120, help="seconds per test")
    ap.add_argument("names", nargs="*")
    args = ap.parse_args()

    names = args.names or sorted(p.name for p in (STAGE / "tests").glob("test_*") if p.is_file())
    if not names:
        sys.exit(f"no tests in {STAGE / 'tests'} (build and install first)")
    cfg = lf_target.load_target()
    remote = cfg["LF_REMOTE_DIR"]
    if not args.no_deploy:
        lf_target.ssh(cfg, f"mkdir -p {shlex.quote(remote)}")
        lf_target.scp_to(cfg, sorted(STAGE.iterdir()), remote)
        lf_target.ssh(cfg, f"cd {shlex.quote(remote)} && chmod -R a+x bin tests tools sdp system 2>/dev/null; true")

    failed = []
    total_checks = 0
    for name in names:
        cmd = f"cd {shlex.quote(remote)} && ./tests/{shlex.quote(name)} 2>&1"
        try:
            r = lf_target.ssh(cfg, cmd, check=False, capture=True, timeout=args.timeout, retries=0)
        except Exception as e:  # noqa: BLE001 - report and continue with the next test
            print(f"FAIL {name}: {e}")
            failed.append(name)
            continue
        out = r.stdout or ""
        m = RESULT.search(out)
        ok = r.returncode == 0 and m is not None and m.group(3) == "0"
        if m:
            total_checks += int(m.group(2))
        print(f"{'PASS' if ok else 'FAIL'} {name}" + (f" ({m.group(2)} checks, {m.group(3)} failures)" if m else
                                                       f" (exit {r.returncode}, no result line)"))
        if not ok:
            failed.append(name)
            print("    " + out.rstrip().replace("\n", "\n    "))
    print(f"{len(names) - len(failed)}/{len(names)} test programs passed, {total_checks} checks")
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
