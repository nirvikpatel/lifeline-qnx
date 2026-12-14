#!/usr/bin/env python3
"""Send webcam frames to camrx on the QNX VM (TCP 5600, lf_frame_hdr + JPEG or RGB24 payload).

Sends the newest camera frame at a fixed rate, sends an echo message every second to measure the network
round trip (Requirement 2.6), reconnects once per second if the connection drops (2.4) and can record the
frames to a clip file for repeatable replay by `camrx -r` (2.3). Host tools only capture and send; every
driver-state decision is made on QNX.

Usage: python host/camsend.py [--format jpeg|rgb] [--seconds N] [--fps 15] [--host IP] [--camera 0]
       [--synthetic] [--record clip.lfc] [--offline] [--list-cameras]
  --camera auto   phone camera (LiteCam) when it has a picture, else the laptop webcam (needs pygrabber)
  --video FILE    a recorded video (e.g. filmed in the car) instead of a camera, played in real time
  --seconds 0     run until Ctrl+C (default)
  --synthetic     moving test pattern instead of the webcam
  --record FILE   also write every sent frame to FILE (clip format: common/lf_clip.h)
  --offline       record only, do not connect to QNX
Default host is LF_TARGET from tools/target.env.
"""
import argparse
import socket
import struct
import sys
import threading
import time
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import lf_target  # noqa: E402

# struct lf_frame_hdr (common/lf_msg.h): magic, version, format, seq, payload_len, sender_ts_ns, width, height,
# reserved
HDR = struct.Struct("<IHHIIQHHI")
assert HDR.size == 32
MAGIC = 0x4D52464C  # 'LFRM'
VERSION = 1
FMT_JPEG, FMT_RGB24, FMT_ECHO = 1, 2, 0xFFFF
CLIP_HDR = struct.Struct("<8sII")  # struct lf_clip_file_hdr
CLIP_MAGIC = b"LFCLIP1\n"


# Cameras tried first by --camera auto, in order (substring of the DirectShow name, case-insensitive). LiteCam is
# the phone-camera app; with no phone connected it is skipped because it gives no picture.
PREFERRED_CAMERAS = ("LiteCam",)
# Cameras whose image is mirrored left-right; --mirror auto flips them back.
MIRRORED_CAMERAS = ("LiteCam",)


def camera_names():
    """DirectShow video input names in OpenCV CAP_DSHOW index order, or [] if pygrabber is not installed."""
    try:
        from pygrabber.dshow_graph import FilterGraph
        return FilterGraph().get_input_devices()
    except Exception:  # ImportError, or COM errors on a machine without DirectShow
        return []


def _has_picture(cap):
    """True if the camera gives frames that are not all black (a virtual camera with no source sends black)."""
    for _ in range(10):  # the first frames of some cameras are black while they start
        ok, f = cap.read()
        if ok and f is not None and f.size and float(f.mean()) > 3.0:
            return True
    return False


def open_camera(spec):
    """Open a camera by index, by name substring, or 'auto' (preferred names that have a picture, else the
    first other camera). Returns (cv2.VideoCapture, description)."""
    import cv2
    names = camera_names()
    if spec.isdigit():
        i = int(spec)
        return cv2.VideoCapture(i, cv2.CAP_DSHOW), f"{i}: {names[i] if i < len(names) else 'camera'}"
    if spec != "auto":
        for i, n in enumerate(names):
            if spec.lower() in n.lower():
                return cv2.VideoCapture(i, cv2.CAP_DSHOW), f"{i}: {n}"
        sys.exit(f"no camera named like '{spec}'; cameras: {names or 'unknown (pip install pygrabber)'}")
    if not names:
        print("camera auto: pygrabber not installed (pip install pygrabber), using camera 0", flush=True)
        return cv2.VideoCapture(0, cv2.CAP_DSHOW), "0"
    for pref in PREFERRED_CAMERAS:
        for i, n in enumerate(names):
            if pref.lower() in n.lower():
                cap = cv2.VideoCapture(i, cv2.CAP_DSHOW)
                if cap.isOpened() and _has_picture(cap):
                    return cap, f"{i}: {n}"
                cap.release()
                print(f"camera auto: {n} gives no picture (phone not connected?), skipping", flush=True)
    # Fallback: the first camera that is not a virtual one (the laptop webcam), else camera 0.
    virtual = ("virtual",) + tuple(p.lower() for p in PREFERRED_CAMERAS)
    i = next((k for k, n in enumerate(names) if not any(v in n.lower() for v in virtual)), 0)
    return cv2.VideoCapture(i, cv2.CAP_DSHOW), f"{i}: {names[i]}"


class Camera:
    """Keeps the newest frame and its capture time from a capture thread, so sending never waits on the camera."""

    def __init__(self, spec, width, height, synthetic, mirror="auto", video=None):
        self.width, self.height = width, height
        self.synthetic = synthetic
        self.video = video
        self.ended = False  # video file: True after the last frame
        self.count = 0
        self.lock = threading.Lock()
        self.stop = False
        self.flip = False
        if video:
            import cv2
            self.cap = cv2.VideoCapture(str(video))
            ok, f = self.cap.read()
            if not ok:
                sys.exit(f"cannot read video {video}")
            self.fps = self.cap.get(cv2.CAP_PROP_FPS) or 30.0
            n = int(self.cap.get(cv2.CAP_PROP_FRAME_COUNT))
            self.flip = mirror == "on"
            print(f"camera video {video} ({f.shape[1]}x{f.shape[0]}, {self.fps:.1f} fps, {n / self.fps:.0f} s)"
                  f"{', un-mirrored' if self.flip else ''}", flush=True)
            self.frame = self._fit(f)
        elif not synthetic:
            import cv2
            self.cap, desc = open_camera(spec)
            # LiteCam sends a mirrored (selfie-view) image: head turns read with the wrong sign (pose check
            # 2026-12-07: head left -23 deg, head right +41 deg). dsm_ai needs the true camera view.
            self.flip = mirror == "on" or (mirror == "auto" and any(p.lower() in desc.lower()
                                                                     for p in MIRRORED_CAMERAS))
            print(f"camera {desc}{', un-mirrored' if self.flip else ''}", flush=True)
            self.cap.set(cv2.CAP_PROP_FRAME_WIDTH, width)
            self.cap.set(cv2.CAP_PROP_FRAME_HEIGHT, height)
            self.cap.set(cv2.CAP_PROP_FPS, 30)
            ok, f = self.cap.read()
            if not ok:
                sys.exit(f"cannot read from camera {desc} (in use by another app, or camera access is off)")
            if f.shape[1] != width or f.shape[0] != height:
                f = cv2.resize(f, (width, height))
            self.frame = cv2.flip(f, 1) if self.flip else f
        else:
            self.frame = np.zeros((height, width, 3), np.uint8)
        self.ts_ns = time.perf_counter_ns()
        threading.Thread(target=self._run, daemon=True).start()

    def _fit(self, f):
        """Video frames: centre-crop to the output aspect ratio (no stretching), resize, optional un-mirror."""
        import cv2
        h, w = f.shape[:2]
        want = self.width / self.height
        if w / h > want:
            cw = int(round(h * want))
            f = f[:, (w - cw) // 2:(w - cw) // 2 + cw]
        elif w / h < want:
            ch = int(round(w / want))
            f = f[(h - ch) // 2:(h - ch) // 2 + ch]
        f = cv2.resize(f, (self.width, self.height), interpolation=cv2.INTER_AREA)
        return cv2.flip(f, 1) if self.flip else f

    def _run(self):
        import cv2
        t = 0
        start, idx = time.perf_counter(), 0
        while not self.stop:
            if self.video:  # play at the file's own frame rate, in real time
                idx += 1
                time.sleep(max(0.0, start + idx / self.fps - time.perf_counter()))
                ok, f = self.cap.read()
                if not ok:
                    self.ended = True
                    return
                f = self._fit(f)
            elif self.synthetic:
                time.sleep(1 / 30)
                t += 1
                f = np.empty((self.height, self.width, 3), np.uint8)
                x = (np.arange(self.width, dtype=np.uint16) + t * 4) % 256
                f[...] = x[None, :, None].astype(np.uint8)
                f[:, :, 1] = (np.arange(self.height)[:, None] + t) % 256
            else:
                ok, f = self.cap.read()
                if not ok:
                    continue
                if f.shape[1] != self.width or f.shape[0] != self.height:
                    f = cv2.resize(f, (self.width, self.height))
                if self.flip:
                    f = cv2.flip(f, 1)
            ts = time.perf_counter_ns()
            with self.lock:
                self.frame, self.ts_ns = f, ts
                self.count += 1

    def latest(self):
        with self.lock:
            return self.frame, self.count, self.ts_ns

    def close(self):
        self.stop = True
        if not self.synthetic:
            time.sleep(0.1)
            self.cap.release()


class Link:
    """One TCP connection to camrx plus a thread that collects echo replies."""

    def __init__(self, host, port, rtts):
        self.sock = socket.create_connection((host, port), timeout=3)
        self.sock.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.sock.settimeout(5)  # a send blocked for 5 s means the peer is gone
        self.echo_sent = {}
        self.rtts = rtts
        self.thread = threading.Thread(target=self._rx, daemon=True)
        self.thread.start()

    def _rx(self):
        buf = b""
        try:
            while True:
                chunk = self.sock.recv(4096)
                if not chunk:
                    return
                buf += chunk
                while len(buf) >= HDR.size:
                    h = HDR.unpack_from(buf)
                    buf = buf[HDR.size:]
                    t = self.echo_sent.pop(h[3], None)
                    if h[0] == MAGIC and h[2] == FMT_ECHO and t is not None:
                        self.rtts.append(time.perf_counter() - t)
        except OSError:
            return

    def send(self, data):
        self.sock.sendall(data)

    def echo(self, seq):
        self.echo_sent[seq] = time.perf_counter()
        self.sock.sendall(HDR.pack(MAGIC, VERSION, FMT_ECHO, seq, 0, time.perf_counter_ns(), 0, 0, 0))

    def close(self):
        # Half-close, then wait for camrx to close its side, so neither end sees a reset.
        try:
            self.sock.shutdown(socket.SHUT_WR)
        except OSError:
            pass
        self.thread.join(timeout=3)
        self.sock.close()


def raise_priority(normal):
    if sys.platform != "win32":
        return
    import ctypes
    # Default Windows timer resolution is 15.6 ms, which makes time.sleep() pacing jitter by that much.
    ctypes.WinDLL("winmm").timeBeginPeriod(1)
    if not normal:
        # The VM runs at VMware priority "high" (needed for G1 timer jitter), which starves normal-priority
        # processes: in G2, JPEG encodes took up to 180 ms and sends paused for 200-280 ms.
        k32 = ctypes.WinDLL("kernel32", use_last_error=True)
        # Handles are pointer-sized: without these declarations ctypes passes a truncated 32-bit int and the
        # call fails (it did in the G2 runs, which therefore ran at normal priority).
        k32.GetCurrentProcess.restype = ctypes.c_void_p
        k32.SetPriorityClass.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
        k32.SetPriorityClass.restype = ctypes.c_int
        if not k32.SetPriorityClass(k32.GetCurrentProcess(), 0x80):  # HIGH_PRIORITY_CLASS
            print(f"warning: could not raise process priority (error {ctypes.get_last_error()})", file=sys.stderr)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    # Default JPEG (G2, evidence/g2/README.md): RGB24 costs io-sock on QNX about 75% of one vCPU, JPEG about 6%
    # plus 4-5 ms decode per frame.
    ap.add_argument("--format", choices=("rgb", "jpeg"), default="jpeg")
    ap.add_argument("--host")
    ap.add_argument("--port", type=int, default=5600)
    ap.add_argument("--fps", type=float, help="frames per second (default: 15 for a camera, the file rate up to 30 for --video)")
    ap.add_argument("--seconds", type=float, default=0.0, help="0 = until Ctrl+C")
    ap.add_argument("--width", type=int, default=640)
    ap.add_argument("--height", type=int, default=480)
    ap.add_argument("--quality", type=int, default=85, help="JPEG quality")
    ap.add_argument("--camera", default="auto",
                    help="auto (phone via LiteCam if it has a picture, else laptop webcam), an index, or a name")
    ap.add_argument("--list-cameras", action="store_true", help="print camera names and exit")
    ap.add_argument("--video", type=Path, help="send a recorded video file (e.g. from the phone) instead of a camera; "
                                               "stops at the end of the file")
    ap.add_argument("--mirror", choices=("auto", "on", "off"), default="auto",
                    help="flip the image left-right (auto: for cameras known to send a mirrored image)")
    ap.add_argument("--synthetic", action="store_true")
    ap.add_argument("--record", type=Path, help="write sent frames to this clip file")
    ap.add_argument("--offline", action="store_true", help="do not connect (use with --record)")
    ap.add_argument("--echo-interval", type=float, default=1.0, help="seconds between echo messages")
    ap.add_argument("--normal-priority", action="store_true",
                    help="do not raise the Windows process priority to High")
    args = ap.parse_args()
    if args.list_cameras:
        for i, n in enumerate(camera_names()):
            print(f"{i}: {n}")
        return
    if args.fps is None:
        args.fps = 15.0 if not args.video else 30.0  # lowered to the file rate below
    if not (1 <= args.fps <= 30 and 0 < args.width <= 1280 and 0 < args.height <= 720 and 1 <= args.quality <= 100):
        sys.exit("fps 1..30, width <= 1280, height <= 720, quality 1..100")
    if args.offline and not args.record:
        sys.exit("--offline needs --record")
    host = None if args.offline else (args.host or lf_target.load_target()["LF_TARGET"])

    import cv2
    raise_priority(args.normal_priority)
    cam = Camera(args.camera, args.width, args.height, args.synthetic, args.mirror, args.video)
    if args.video and "--fps" not in sys.argv:
        args.fps = min(30.0, cam.fps)  # every frame of the recording, played in real time

    clip = None
    clip_frames = 0
    clip_t0 = None
    if args.record:
        args.record.parent.mkdir(parents=True, exist_ok=True)
        clip = open(args.record, "wb")
        clip.write(CLIP_HDR.pack(CLIP_MAGIC, 1, 0))

    rtts = []
    link = None
    next_connect = 0.0
    connects = drops = 0

    fmt = FMT_JPEG if args.format == "jpeg" else FMT_RGB24
    period = 1.0 / args.fps
    t0 = time.perf_counter()
    next_echo = t0
    n = seq = echo_seq = 0
    sent_frames = sent_bytes = 0
    send_ms, encode_ms, late = [], [], 0
    slow = []  # 5 slowest frames: (total s, seq, wake ms, encode ms, send ms)
    repeated = 0
    last_cam = -1
    try:
        while True:
            due = t0 + n * period
            now = time.perf_counter()
            if (args.seconds and now - t0 >= args.seconds) or cam.ended:
                break
            if due > now:
                time.sleep(due - now)
            elif now - due > period:
                # More than a period behind (e.g. after a connect attempt): resynchronise instead of sending a
                # burst of frames to catch up.
                late += 1
                n = int((now - t0) / period)
                due = t0 + n * period
            n += 1
            woke = time.perf_counter()

            if host and link is None and woke >= next_connect:
                try:
                    link = Link(host, args.port, rtts)
                    connects += 1
                    print(f"connected to {host}:{args.port}", flush=True)
                except OSError as e:
                    if connects == 0 and drops == 0 and next_connect == 0.0:
                        print(f"cannot connect to {host}:{args.port} ({e}), retrying every second", flush=True)
                    next_connect = woke + 1.0  # Requirement 2.4: retry once per second

            if link is None and clip is None:
                continue
            frame, cam_count, cap_ns = cam.latest()
            repeated += cam_count == last_cam
            last_cam = cam_count
            e0 = time.perf_counter()
            if fmt == FMT_JPEG:
                ok, enc = cv2.imencode(".jpg", frame, [cv2.IMWRITE_JPEG_QUALITY, args.quality])
                if not ok:
                    sys.exit("JPEG encode failed")
                payload = enc.tobytes()
            else:
                payload = cv2.cvtColor(frame, cv2.COLOR_BGR2RGB).tobytes()
            encode_ms.append((time.perf_counter() - e0) * 1e3)
            # sender_ts_ns: capture time, perf_counter clock (monotonic_ns ticks in 15.6 ms steps on Windows)
            hdr = HDR.pack(MAGIC, VERSION, fmt, seq, len(payload), cap_ns, args.width, args.height, 0)
            seq += 1
            if clip:
                clip_t0 = cap_ns if clip_t0 is None else clip_t0
                clip.write(struct.pack("<Q", max(0, cap_ns - clip_t0)) + hdr + payload)
                clip_frames += 1
            if link is None:
                continue
            s0 = time.perf_counter()
            try:
                link.send(hdr + payload)
                if time.perf_counter() >= next_echo:
                    link.echo(echo_seq)
                    echo_seq += 1
                    next_echo = time.perf_counter() + args.echo_interval
            except OSError as e:
                print(f"connection lost: {e}; reconnecting", flush=True)
                drops += 1
                link.sock.close()
                link = None
                next_connect = time.perf_counter() + 1.0
                continue
            s1 = time.perf_counter()
            send_ms.append((s1 - s0) * 1e3)
            slow.append((s1 - due, seq - 1, (woke - due) * 1e3 if woke > due else 0.0, encode_ms[-1], send_ms[-1]))
            slow.sort(reverse=True)
            del slow[5:]
            sent_frames += 1
            sent_bytes += len(payload)
            if sent_frames % int(args.fps * 10) == 0:
                el = time.perf_counter() - t0
                print(f"t={el:5.0f}s sent {sent_frames} frames, {sent_frames / el:5.2f} fps, "
                      f"{sent_bytes / el / 1e6:5.2f} MB/s", flush=True)
    except KeyboardInterrupt:
        pass
    finally:
        el = time.perf_counter() - t0
        if link:
            link.close()
        cam.close()
        if clip:
            clip.seek(0)
            clip.write(CLIP_HDR.pack(CLIP_MAGIC, 1, clip_frames))
            clip.close()

    def p(v, q):
        return float(np.percentile(v, q)) if len(v) else float("nan")

    print(f"camsend summary: format {args.format.upper()}, {args.width}x{args.height}, target {args.fps} fps, "
          f"{'synthetic' if args.synthetic else 'webcam'}")
    print(f"  sent {sent_frames} frames in {el:.1f} s = {sent_frames / el:.2f} fps, {sent_bytes / el / 1e6:.2f} MB/s, "
          f"mean payload {sent_bytes / max(sent_frames, 1) / 1e3:.1f} kB, late sends {late}, "
          f"connections {connects}, drops {drops}")
    _, captured, _ = cam.latest()
    print(f"  camera frames captured {captured} ({captured / el:.1f} fps), "
          f"sends that repeated the previous camera frame {repeated}")
    print(f"  encode/convert ms p50 {p(encode_ms, 50):.2f} max {max(encode_ms, default=0):.2f}; "
          f"sendall ms p50 {p(send_ms, 50):.2f} p99 {p(send_ms, 99):.2f} max {max(send_ms, default=0):.2f}")
    for total, s, wake, enc, snd in slow:
        print(f"  slow frame {s}: {total * 1e3:.0f} ms from due time to sent (wake-up late {wake:.0f}, "
              f"encode {enc:.0f}, send {snd:.0f})")
    r = [x * 1e3 for x in rtts]
    print(f"  echo RTT ({len(r)} of {echo_seq}) ms: p50 {p(r, 50):.2f} p99 {p(r, 99):.2f} max {max(r, default=0):.2f}")
    if clip:
        print(f"  recorded {clip_frames} frames to {args.record}")


if __name__ == "__main__":
    main()
