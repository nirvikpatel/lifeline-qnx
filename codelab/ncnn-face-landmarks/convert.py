#!/usr/bin/env python3
"""Convert the MediaPipe face landmark model to ncnn, and check every step against a reference runtime.

  python convert.py onnx    TFLite -> ONNX with tf2onnx, checked against Google's TFLite runtime (LiteRT)
  python convert.py ncnn    ONNX -> ncnn with pnnx, then try to load the result in ncnn
  python convert.py fix     rewrite the Pad layers pnnx leaves unconverted as ncnn Padding layers
  python convert.py check   run ncnn and onnxruntime on the same inputs; write work/expected.bin

Each check runs two inputs: random pixels (seed 0) and the face crop from make_input.py (work/input.bin).
A step fails if the worst landmark difference is more than 0.01 pixels.
"""
import argparse
import os
import subprocess
import sys
import warnings
from pathlib import Path

# Keep TensorFlow quiet: tf2onnx imports it, and its start-up messages are not about this codelab.
os.environ.setdefault("TF_CPP_MIN_LOG_LEVEL", "3")
os.environ.setdefault("TF_ENABLE_ONEDNN_OPTS", "0")
warnings.filterwarnings("ignore", message=r"\s*Warning: tf.lite.Interpreter is deprecated")

import numpy as np

WORK = Path(__file__).resolve().parent / "work"
TFLITE = WORK / "face_landmarks_detector.tflite"
ONNX = WORK / "face_landmark.onnx"
PARAM = WORK / "face_landmark.ncnn.param"
BIN = WORK / "face_landmark.ncnn.bin"
SHAPE = (1, 256, 256, 3)        # NHWC: one 256 x 256 RGB image, values 0..1
TOLERANCE_PX = 0.01


def inputs():
    """The two test inputs: random pixels, and the face crop if make_input.py has run."""
    yield "random pixels", np.random.default_rng(0).uniform(0.0, 1.0, SHAPE).astype(np.float32)
    crop = WORK / "input.bin"
    if crop.exists():
        yield "face crop", np.fromfile(crop, dtype=np.float32).reshape(SHAPE)
    else:
        print("  (work/input.bin not found: run python make_input.py to also check the face crop)")


def onnxruntime_session():
    import onnxruntime as ort
    return ort.InferenceSession(str(ONNX), providers=["CPUExecutionProvider"])


def run_onnx(sess, x):
    """Landmarks (478 x 3, crop pixels) and the face presence logit."""
    out = dict(zip([o.name for o in sess.get_outputs()], sess.run(None, {sess.get_inputs()[0].name: x})))
    return out["Identity"].reshape(478, 3), float(out["Identity_1"].ravel()[0])


def report(what, landmarks, ref_landmarks, logit, ref_logit):
    d = float(np.max(np.abs(landmarks - ref_landmarks)))
    print(f"  {what:14} landmarks: max difference {d:.6f} px   presence logit: {logit:+.4f} vs {ref_logit:+.4f}")
    return d


def cmd_onnx():
    import tf2onnx
    from ai_edge_litert.interpreter import Interpreter
    print(f"tf2onnx {tf2onnx.__version__}: {TFLITE.name} -> {ONNX.name}")
    tf2onnx.convert.from_tflite(str(TFLITE), opset=13, output_path=str(ONNX))
    lite = Interpreter(str(TFLITE))
    lite.allocate_tensors()
    sess = onnxruntime_session()
    print("check against Google's TFLite runtime (LiteRT):")
    worst = 0.0
    for what, x in inputs():
        lite.set_tensor(lite.get_input_details()[0]["index"], x)
        lite.invoke()
        ref = {d["name"]: lite.get_tensor(d["index"]) for d in lite.get_output_details()}
        lm, logit = run_onnx(sess, x)
        worst = max(worst, report(what, lm, ref["Identity"].reshape(478, 3), logit, float(ref["Identity_1"].ravel()[0])))
    return worst


def cmd_ncnn():
    exe = WORK / "pnnx" / ("pnnx.exe" if os.name == "nt" else "pnnx")
    if not exe.exists():
        sys.exit(f"{exe} not found: run python get_files.py first")
    print(f"pnnx 20261020: {ONNX.name} -> {PARAM.name} + {BIN.name}")
    shape = "inputshape=[" + ",".join(str(s) for s in SHAPE) + "]"
    # pnnx prints UTF-8. Say so, or Windows decodes its output with the console code page and fails.
    log = subprocess.run([str(exe), ONNX.name, shape, "fp16=0"], cwd=WORK, capture_output=True,
                         text=True, encoding="utf-8", errors="replace")
    (WORK / "pnnx.log").write_text(log.stdout + log.stderr, encoding="utf-8")
    if log.returncode != 0:
        sys.exit(f"pnnx failed (exit {log.returncode}), see work/pnnx.log")
    for line in (log.stdout + log.stderr).splitlines():
        if line.startswith("ignore"):
            print("  pnnx says:", line)
    # pnnx also writes intermediate files; only the .ncnn.param and .ncnn.bin are needed.
    for suffix in (".pnnx.param", ".pnnx.bin", ".pnnx.onnx", ".pnnxsim.onnx", "_pnnx.py", "_ncnn.py"):
        (WORK / f"face_landmark{suffix}").unlink(missing_ok=True)
    layers = [line.split()[0] for line in PARAM.read_text(encoding="utf-8").splitlines()[2:]]
    counts = sorted(((t, layers.count(t)) for t in set(layers)), key=lambda p: (-p[1], p[0]))
    print(f"  {len(layers)} layers:", ", ".join(f"{n} {t}" for t, n in counts))
    import ncnn
    net = ncnn.Net()
    ret = net.load_param(str(PARAM))
    print(f"  ncnn load_param returned {ret}" + ("" if ret == 0 else ": ncnn cannot load this model yet"))
    return None


def channel_pads():
    """The ONNX Pad nodes, in graph order, as the number of zero channels each one appends.
    MediaPipe adds zero channels before some residual additions, where a block makes the tensor wider."""
    import onnx
    from onnx import numpy_helper
    model = onnx.load(str(ONNX))
    consts = {i.name: numpy_helper.to_array(i) for i in model.graph.initializer}
    consts.update({n.output[0]: numpy_helper.to_array(n.attribute[0].t) for n in model.graph.node if n.op_type == "Constant"})
    found = []
    for node in model.graph.node:
        if node.op_type != "Pad":
            continue
        pads = [int(p) for p in consts[node.input[1]]]    # ONNX order: begin of each axis, then end of each axis
        # tf2onnx works in NCHW inside the graph: axes N, C, H, W, so index 5 is "channels added at the end".
        if len(pads) != 8 or any(p for i, p in enumerate(pads) if i != 5):
            sys.exit(f"Pad {node.name} has pads {pads}: not a plain channel pad, this script does not handle it")
        found.append((node.name, pads[5]))
    return found


def cmd_fix():
    pads = channel_pads()
    lines = PARAM.read_text(encoding="utf-8").splitlines()
    rows = [i for i, line in enumerate(lines) if line.split()[:1] == ["Pad"]]
    if not rows:
        print("no Pad layers left: nothing to fix")
        return None
    if len(rows) != len(pads):
        sys.exit(f"{len(rows)} Pad layers in {PARAM.name} but {len(pads)} channel pads in the ONNX file")
    for i, (onnx_name, channels) in zip(rows, pads):
        f = lines[i].split()   # type, name, input count, output count, input blob, output blob
        # ncnn Padding parameters: 0..3 = top, bottom, left, right; 4 = type (0 = constant); 5 = value;
        # 7 = channels added in front; 8 = channels added behind.
        lines[i] = f"{'Padding':<24} {f[1]:<24} {' '.join(f[2:6])} 0=0 1=0 2=0 3=0 4=0 5=0.000000e+00 7=0 8={channels}"
        print(f"  {f[1]} (ONNX {onnx_name}): Pad -> Padding, {channels} zero channels behind")
    PARAM.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")   # same bytes on Windows and Linux
    import ncnn
    print(f"  ncnn load_param returned {ncnn.Net().load_param(str(PARAM))}")
    return None


def cmd_check():
    import ncnn
    net = ncnn.Net()
    net.opt.num_threads = 1
    net.opt.use_vulkan_compute = False
    net.opt.use_fp16_storage = net.opt.use_fp16_packed = net.opt.use_fp16_arithmetic = False
    net.opt.use_bf16_storage = False
    if net.load_param(str(PARAM)) != 0 or net.load_model(str(BIN)) != 0:
        sys.exit("ncnn cannot load the model: run python convert.py ncnn and python convert.py fix first")
    sess = onnxruntime_session()
    print(f"ncnn {ncnn.__version__} on the PC vs onnxruntime:")
    worst = 0.0
    for what, x in inputs():
        ex = net.create_extractor()
        # The NHWC image goes in as an ncnn Mat with w=3, h=256, c=256 (see the codelab for why).
        ex.input("in0", ncnn.Mat(np.ascontiguousarray(x[0])))
        _, lm = ex.extract("out0")
        _, logit = ex.extract("out1")
        ref_lm, ref_logit = run_onnx(sess, x)
        worst = max(worst, report(what, np.array(lm).reshape(478, 3), ref_lm, float(np.array(logit).ravel()[0]), ref_logit))
        if what == "face crop":
            np.concatenate([ref_lm.ravel(), [ref_logit]]).astype(np.float32).tofile(WORK / "expected.bin")
            print("  wrote work/expected.bin: onnxruntime's answer for the face crop, to compare with QNX later")
    return worst


def main():
    sys.stdout.reconfigure(line_buffering=True)   # keep our lines in order with ncnn's own messages
    steps = {"onnx": cmd_onnx, "ncnn": cmd_ncnn, "fix": cmd_fix, "check": cmd_check}
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("step", choices=list(steps))
    worst = steps[ap.parse_args().step]()
    if worst is not None:
        ok = worst <= TOLERANCE_PX
        print(f"{'OK' if ok else 'FAILED'}: worst landmark difference {worst:.6f} px (limit {TOLERANCE_PX} px)")
        sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
