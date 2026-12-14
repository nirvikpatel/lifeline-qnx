#!/usr/bin/env python3
"""Keyboard driver controls for the simulated car: sends lf_driver_inputs to vehsim (TCP 5601) at 50 Hz.

Keys (read only while this console window has focus):
  Left / Right   steer            Up      accelerator        Down    brake
  A              Assisted Mode on/off                         W / S   set speed +5 / -5 km/h
  Space          I'm OK button (held while pressed)           Q / Esc quit
Like camsend, this tool only sends inputs; vehsim and vctl decide what the car does. Reconnects once per
second if the connection drops (Requirement 2.4). Windows only (uses GetAsyncKeyState).

Usage: python host/drive.py [--host IP] [--port 5601] [--assist] [--script file.csv]
  --assist   Assisted Mode on from the start (no need to press A in time)
  --script   replay scripted inputs instead of the keyboard: CSV lines t_s,steering,accel,brake,flags
"""
import argparse
import csv
import ctypes
import socket
import struct
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import lf_target  # noqa: E402

# struct lf_driver_inputs (common/lf_msg.h): magic, version, flags, seq, steering, accelerator, brake, sender_ts_ns
MSG = struct.Struct("<IHHIfffQ")
assert MSG.size == 32
MAGIC, VERSION = 0x4944464C, 1  # 'LFDI'
ASSIST_ON, OK_BUTTON, SET_UP, SET_DOWN = 1, 2, 4, 8
RATE_HZ = 50

VK = {"left": 0x25, "up": 0x26, "right": 0x27, "down": 0x28, "space": 0x20, "a": 0x41, "w": 0x57, "s": 0x53,
      "q": 0x51, "esc": 0x1B}


class Keys:
    def __init__(self):
        self.u32 = ctypes.WinDLL("user32")
        self.k32 = ctypes.WinDLL("kernel32")
        self.u32.GetForegroundWindow.restype = ctypes.c_void_p
        self.u32.GetWindow.restype = ctypes.c_void_p
        self.u32.GetWindow.argtypes = [ctypes.c_void_p, ctypes.c_uint]
        self.u32.GetAncestor.restype = ctypes.c_void_p
        self.u32.GetAncestor.argtypes = [ctypes.c_void_p, ctypes.c_uint]
        self.k32.GetConsoleWindow.restype = ctypes.c_void_p
        self.console = self.k32.GetConsoleWindow()
        # In Windows Terminal the console window is a hidden pseudo-window owned by the terminal window, so
        # the window that has focus is its owner (2026-12-07: no key worked in a Windows Terminal tab).
        self.mine = {w for w in (self.console, self.u32.GetWindow(self.console, 4),  # GW_OWNER
                                 self.u32.GetAncestor(self.console, 3)) if w}  # GA_ROOTOWNER

    def down(self, name):
        if self.mine and self.u32.GetForegroundWindow() not in self.mine:
            return False  # do not react to keys typed into other windows
        return bool(self.u32.GetAsyncKeyState(VK[name]) & 0x8000)


def connect(host, port):
    s = socket.create_connection((host, port), timeout=2)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    s.settimeout(2)
    return s


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host")
    ap.add_argument("--port", type=int, default=5601)
    ap.add_argument("--script", type=Path)
    ap.add_argument("--assist", action="store_true",
                    help="start with Assisted Mode on (it holds the speed the car has when it connects)")
    args = ap.parse_args()
    host = args.host or lf_target.load_target()["LF_TARGET"]
    if sys.platform == "win32":
        ctypes.WinDLL("winmm").timeBeginPeriod(1)

    script = None
    if args.script:
        with open(args.script, newline="") as f:
            script = [tuple(float(x) for x in row) for row in csv.reader(f) if row and not row[0].startswith("#")]
    keys = Keys() if script is None else None

    sock, next_try, seq = None, 0.0, 0
    steer, assist, prev_a = 0.0, args.assist, False
    t0 = time.perf_counter()
    period = 1.0 / RATE_HZ
    n = 0
    print("drive.py: arrows steer/accelerate/brake, A assist, W/S set speed, Space I'm OK, Q quit")
    try:
        while True:
            n += 1
            due = t0 + n * period
            now = time.perf_counter()
            if due > now:
                time.sleep(due - now)
            if script is not None:
                el = time.perf_counter() - t0
                row = None
                for r in script:
                    if r[0] <= el:
                        row = r
                if script and el > script[-1][0] + 1.0:
                    break
                steer, acc, brk, flags = (row[1], row[2], row[3], int(row[4])) if row else (0, 0, 0, 0)
            else:
                if keys.down("q") or keys.down("esc"):
                    break
                target = -1.0 if keys.down("left") else (1.0 if keys.down("right") else 0.0)
                steer += max(-0.08, min(0.08, target - steer))  # ramp: full lock in about 0.25 s
                acc = 1.0 if keys.down("up") else 0.0
                brk = 1.0 if keys.down("down") else 0.0
                a = keys.down("a")
                if a and not prev_a:
                    assist = not assist
                    print(f"\nAssisted Mode {'ON' if assist else 'OFF'}")
                prev_a = a
                flags = (ASSIST_ON if assist else 0) | (OK_BUTTON if keys.down("space") else 0) | \
                        (SET_UP if keys.down("w") else 0) | (SET_DOWN if keys.down("s") else 0)

            if sock is None and time.perf_counter() >= next_try:
                try:
                    sock = connect(host, args.port)
                    print(f"\nconnected to {host}:{args.port}")
                except OSError as e:
                    next_try = time.perf_counter() + 1.0
                    print(f"\rno connection to vehsim ({e}), retrying", end="")
            if sock is None:
                continue
            msg = MSG.pack(MAGIC, VERSION, flags, seq, float(steer), float(acc), float(brk), time.perf_counter_ns())
            seq += 1
            try:
                sock.sendall(msg)
            except OSError as e:
                print(f"\nconnection lost ({e}), reconnecting")
                sock.close()
                sock, next_try = None, time.perf_counter() + 1.0
            if n % 10 == 0 and script is None:
                print(f"\rsteer {steer:+.2f} acc {acc:.0f} brake {brk:.0f} assist {'on ' if assist else 'off'} "
                      f"ok {'yes' if flags & OK_BUTTON else 'no '}", end="", flush=True)
    except KeyboardInterrupt:
        pass
    finally:
        if sock:
            sock.close()
        print()


if __name__ == "__main__":
    main()
