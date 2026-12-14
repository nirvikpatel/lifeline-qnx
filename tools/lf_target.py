"""Shared helpers for host tools that talk to the QNX VM (ssh/scp with the Windows OpenSSH client)."""
import os
import shlex
import subprocess
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
TARGET_ENV = REPO / "tools" / "target.env"


def load_target():
    """Return target settings. tools/target.env wins; environment variables only fill keys the file lacks
    (env.ps1 copies the file into the session, so a session variable may be stale after the file changes)."""
    defaults = {
        "LF_TARGET": "",
        "LF_USER": "root",
        "LF_REMOTE_DIR": "/data/lifeline",
        "LF_SSH_OPTS": "",
    }
    from_file = {}
    if TARGET_ENV.exists():
        for line in TARGET_ENV.read_text(encoding="utf-8").splitlines():
            line = line.strip()
            if not line or line.startswith("#") or "=" not in line:
                continue
            key, value = line.split("=", 1)
            from_file[key.strip()] = value.strip()
    cfg = {}
    for key, default in defaults.items():
        cfg[key] = from_file.get(key) or os.environ.get(key) or default
    if not cfg["LF_TARGET"] or "x" in cfg["LF_TARGET"]:
        sys.exit("LF_TARGET is not set: copy tools/target.env.example to tools/target.env and set the VM IP")
    return cfg


def _base_opts(cfg):
    # BatchMode: never hang waiting for a password; ConnectTimeout: fail fast if the VM is down.
    # ServerAlive*: sessions to the VM occasionally stall after connecting (seen 2026-12-02); without
    # keepalives ssh waits forever, with them it exits 255 after about 15 s and the caller can retry.
    return ["-o", "BatchMode=yes", "-o", "ConnectTimeout=10",
            "-o", "ServerAliveInterval=5", "-o", "ServerAliveCountMax=3"] + shlex.split(cfg["LF_SSH_OPTS"])


def dest(cfg):
    return f"{cfg['LF_USER']}@{cfg['LF_TARGET']}"


def _run_with_retry(args, what, capture, timeout, retries, input_text=None):
    """Exit 255 is ssh's own error; a timeout is a stalled connection. Both are retried `retries` times.
    Stalls were seen before the session is set up (2026-12-02), where keepalives do not help. stdin is never
    the terminal (an inherited console stdin was the likely cause of those stalls)."""
    for attempt in range(retries + 1):
        try:
            if input_text is not None:
                # Bytes, not text: Windows text-mode pipes would turn the script's LF line endings into CRLF.
                result = subprocess.run(args, capture_output=capture, input=input_text.encode("utf-8"),
                                        timeout=timeout)
                if capture:
                    result.stdout = result.stdout.decode("utf-8", "replace")
                    result.stderr = result.stderr.decode("utf-8", "replace")
            else:
                result = subprocess.run(args, capture_output=capture, text=True, timeout=timeout,
                                        stdin=subprocess.DEVNULL)
        except subprocess.TimeoutExpired:
            if attempt == retries:
                sys.exit(f"{what}: no response after {timeout} s ({retries + 1} attempts)")
            print(f"{what}: stalled, retrying", file=sys.stderr)
            continue
        if result.returncode != 255 or attempt == retries:
            return result
        print(f"{what}: connection error, retrying", file=sys.stderr)
    return result


def ssh(cfg, command, check=True, capture=False, timeout=None, retries=1, input_text=None):
    """Run a shell command on the VM (input_text, if given, is its stdin). Returns subprocess.CompletedProcess.
    With retries > 0 (only for commands that are safe to run twice) the default timeout is 30 s."""
    args = ["ssh"] + _base_opts(cfg) + [dest(cfg), command]
    if timeout is None and retries > 0:
        timeout = 30
    result = _run_with_retry(args, f"ssh {command!r}", capture, timeout, retries, input_text)
    if check and result.returncode != 0:
        err = (result.stderr or "").strip() if capture else ""
        sys.exit(f"ssh command failed (exit {result.returncode}): {command}\n{err}")
    return result


def run_detached(cfg, script, run_s, tag):
    """Run a shell script on the VM detached from the ssh session and return its output. The script's shell runs
    at FIFO 61 (above every Lifeline process) so it keeps its timing under CPU load; it must start its helpers
    with explicit priorities (on -p).
    Needed for runs that load the CPU above sshd and io-sock (CPU hog scenarios): the session would time
    out, and must not be what the run depends on. Output goes to /tmp/<tag>.out; /tmp/<tag>.done marks the end."""
    import time
    out, done, path, pidf = f"/tmp/{tag}.out", f"/tmp/{tag}.done", f"/tmp/{tag}.sh", f"/tmp/{tag}.pid"
    # Never overlap two runs: wait for a previous one (its pid file names a live shell) to finish.
    for _ in range(120):
        r = ssh(cfg, f"[ -f {pidf} ] && kill -0 $(cat {pidf}) 2>/dev/null && echo BUSY; true", capture=True,
                check=False, timeout=20, retries=1)
        if "BUSY" not in (r.stdout or ""):
            break
        print(f"{tag}: waiting for the previous run on the VM to finish", file=sys.stderr)
        time.sleep(10)
    ssh(cfg, f"rm -f {out} {done}; cat > {path}", capture=True, input_text=f"echo $$ > {pidf}\n" + script,
        retries=0, timeout=30)
    # The launching session may linger or be cut (the script can starve the network); the script keeps running,
    # so a failed or timed-out launch session is not an error.
    try:
        subprocess.run(["ssh"] + _base_opts(cfg) + [dest(cfg), f"(on -p 61f sh {path} > {out} 2>&1; touch {done}) "
                        "< /dev/null > /dev/null 2>&1 &"], stdin=subprocess.DEVNULL, capture_output=True, timeout=20)
    except subprocess.TimeoutExpired:
        pass
    time.sleep(run_s)
    deadline = time.time() + 180
    while time.time() < deadline:
        try:
            r = ssh(cfg, f"[ -f {done} ] && cat {out}", check=False, capture=True, timeout=20, retries=0)
        except SystemExit:
            r = None
        if r is not None and r.returncode == 0:
            return r.stdout
        time.sleep(5)
    sys.exit(f"{tag}: no result after {run_s:.0f} s + 180 s")


def scp_from(cfg, remote_paths, local_dir):
    """Copy remote files into local_dir (created if needed)."""
    Path(local_dir).mkdir(parents=True, exist_ok=True)
    args = ["scp", "-O", "-q"] + _base_opts(cfg) + [f"{dest(cfg)}:{p}" for p in remote_paths] + [str(local_dir)]
    result = _run_with_retry(args, "scp", False, 300, 1)
    if result.returncode != 0:
        sys.exit(f"scp from the VM failed (exit {result.returncode})")


def scp_to(cfg, local_paths, remote_dir):
    """Copy files or folders to remote_dir. Uses the legacy scp protocol (-O) because the image may not
    have an SFTP server."""
    args = ["scp", "-O", "-r", "-q"] + _base_opts(cfg) + [str(p) for p in local_paths]
    args.append(f"{dest(cfg)}:{remote_dir}/")
    # Copying the same files again is safe; 300 s covers the largest stage (about 20 MB).
    result = _run_with_retry(args, "scp", False, 300, 1)
    if result.returncode != 0:
        sys.exit(f"scp failed (exit {result.returncode})")
