#!/usr/bin/env python3
"""Convert the face models in models/ to ncnn (.param/.bin) and check each step against a reference
runtime on random input (Windows only; conversion is not done on QNX).

  face_landmark: ONNX -> ncnn (pnnx), checked against onnxruntime
  face_detector: TFLite -> ONNX (tflite2onnx, checked against the TFLite interpreter) -> ncnn (pnnx,
                 checked against onnxruntime)

pnnx 20261020 does not convert ONNX Pad nodes that add zero channels (MediaPipe "channel_padding" before
residual adds). They are rewritten here as ncnn Padding layers (param 8 = channels added behind).

Requires: pip install pnnx==20261020 ncnn onnx onnxruntime numpy tflite2onnx ai-edge-litert
Usage: python tools/convert_models.py [--name face_landmark] [--name face_detector]
"""
import argparse
import subprocess
import sys
from pathlib import Path

import numpy as np

REPO = Path(__file__).resolve().parent.parent
MODELS = REPO / "models"

# name -> ONNX input shape, layout of that shape, random input range, outputs (ONNX name, ncnn blob)
SPECS = {
    "face_landmark": {"shape": [1, 256, 256, 3], "layout": "nhwc", "range": (0.0, 1.0),
                      "outputs": [("Identity", "out0"), ("Identity_1", "out1")]},
    "face_detector": {"shape": [1, 3, 128, 128], "layout": "nchw", "range": (-1.0, 1.0), "tflite": True,
                      "outputs": [("regressors", "out0"), ("classificators", "out1")]},
}
TOL = 1e-3  # worst difference relative to max(1, |reference|)


def rel_diff(a, b):
    a, b = np.asarray(a).ravel(), np.asarray(b).ravel()
    if a.size != b.size:
        sys.exit(f"size mismatch {a.size} vs {b.size}")
    d = float(np.max(np.abs(a - b)))
    return d, d / max(1.0, float(np.max(np.abs(b))))


def random_input(spec, seed=0):
    lo, hi = spec["range"]
    return np.random.default_rng(seed).uniform(lo, hi, spec["shape"]).astype(np.float32)


def tflite_to_onnx(name, spec):
    """face_detector.tflite (NHWC) -> face_detector.onnx (NCHW input, as tflite2onnx writes it)."""
    import onnxruntime as ort
    import tflite2onnx
    from ai_edge_litert.interpreter import Interpreter
    src, dst = MODELS / f"{name}.tflite", MODELS / f"{name}.onnx"
    tflite2onnx.convert(str(src), str(dst))
    it = Interpreter(str(src))
    it.allocate_tensors()
    sess = ort.InferenceSession(str(dst), providers=["CPUExecutionProvider"])
    x = random_input(spec, 1)  # NCHW
    it.set_tensor(it.get_input_details()[0]["index"], x.transpose(0, 2, 3, 1).copy())
    it.invoke()
    ref = {d["name"]: it.get_tensor(d["index"]) for d in it.get_output_details()}
    out = dict(zip([o.name for o in sess.get_outputs()], sess.run(None, {sess.get_inputs()[0].name: x})))
    worst = 0.0
    for onnx_name, _ in spec["outputs"]:
        d, r = rel_diff(out[onnx_name], ref[onnx_name])
        worst = max(worst, r)
        print(f"  TFLite vs ONNX {onnx_name}: max abs diff {d:.3g}")
    return worst


def pnnx(name, shape):
    shape_arg = "inputshape=[" + ",".join(str(s) for s in shape) + "]"
    subprocess.run(["pnnx", f"{name}.onnx", shape_arg, "fp16=0"], cwd=MODELS, check=True, stdout=subprocess.DEVNULL)
    # Intermediate files pnnx writes next to the input; only .ncnn.param/.ncnn.bin are kept.
    for f in (f"{name}.pnnx.param", f"{name}.pnnx.bin", f"{name}.pnnx.onnx", f"{name}.pnnxsim.onnx",
              f"{name}_pnnx.py", f"{name}_ncnn.py"):
        (MODELS / f).unlink(missing_ok=True)


def channel_pads(onnx_path):
    """ONNX Pad nodes that only append zero channels (NCHW), in graph order: list of channel counts."""
    import onnx
    from onnx import numpy_helper
    m = onnx.load(str(onnx_path))
    inits = {i.name: numpy_helper.to_array(i) for i in m.graph.initializer}
    consts = {n.output[0]: numpy_helper.to_array(n.attribute[0].t) for n in m.graph.node if n.op_type == "Constant"}
    out = []
    for n in m.graph.node:
        if n.op_type != "Pad":
            continue
        pads = inits.get(n.input[1], consts.get(n.input[1]))
        if pads is None:
            sys.exit(f"Pad {n.name}: pads are not constant")
        pads = [int(p) for p in pads]
        if len(pads) != 8 or any(p for i, p in enumerate(pads) if i != 5):
            return None  # spatial padding: pnnx converts it itself
        out.append(pads[5])
    return out


def fix_param(name, pads_in_order):
    path = MODELS / f"{name}.ncnn.param"
    lines = path.read_text(encoding="utf-8").splitlines()
    pad_lines = [i for i, l in enumerate(lines) if l.split()[:1] == ["Pad"]]
    if not pad_lines:
        return
    if pads_in_order is None or len(pad_lines) != len(pads_in_order):
        sys.exit(f"{path.name}: {len(pad_lines)} unconverted Pad layers that are not plain channel pads")
    for i, behind in zip(pad_lines, pads_in_order):
        f = lines[i].split()
        # Padding: 0..3 = top/bottom/left/right, 4 = constant, 5 = value, 7/8 = channels front/behind
        lines[i] = f"{'Padding':<24} {f[1]:<24} {' '.join(f[2:])} 0=0 1=0 2=0 3=0 4=0 5=0.000000e+00 7=0 8={behind}"
        print(f"  {f[1]}: Pad -> Padding (+{behind} channels)")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8")


def compare_ncnn(name, spec):
    import ncnn
    import onnxruntime as ort
    x = random_input(spec, 0)
    sess = ort.InferenceSession(str(MODELS / f"{name}.onnx"), providers=["CPUExecutionProvider"])
    ref = dict(zip([o.name for o in sess.get_outputs()], sess.run(None, {sess.get_inputs()[0].name: x})))

    net = ncnn.Net()
    net.opt.num_threads = 1
    net.opt.use_fp16_storage = net.opt.use_fp16_arithmetic = net.opt.use_fp16_packed = False
    net.opt.use_bf16_storage = False
    net.load_param(str(MODELS / f"{name}.ncnn.param"))
    net.load_model(str(MODELS / f"{name}.ncnn.bin"))
    ex = net.create_extractor()
    # NCHW: Mat(w=W, h=H, c=C). NHWC: pnnx keeps the ONNX input and adds a Permute after it, so the ncnn input
    # is the HWC array as Mat(w=C, h=W, c=H), same memory order as the NHWC tensor.
    ex.input("in0", ncnn.Mat(np.ascontiguousarray(x[0])))
    worst = 0.0
    for onnx_name, blob in spec["outputs"]:
        ret, out = ex.extract(blob)
        if ret != 0:
            sys.exit(f"ncnn extract {blob} failed ({ret})")
        d, r = rel_diff(np.array(out), ref[onnx_name])
        worst = max(worst, r)
        b = ref[onnx_name]
        print(f"  ONNX {onnx_name} vs ncnn {blob}: max abs diff {d:.3g} (range {b.min():.3g}..{b.max():.3g})")
    return worst


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--name", choices=sorted(SPECS), action="append")
    args = ap.parse_args()
    ok = True
    for name in args.name or sorted(SPECS):
        spec = SPECS[name]
        worst = 0.0
        if spec.get("tflite"):
            print(f"{name}: tflite2onnx")
            worst = tflite_to_onnx(name, spec)
        print(f"{name}: pnnx")
        pnnx(name, spec["shape"])
        fix_param(name, channel_pads(MODELS / f"{name}.onnx"))
        worst = max(worst, compare_ncnn(name, spec))
        good = worst < TOL
        ok &= good
        print(f"{name}: {'OK' if good else 'MISMATCH'} (worst relative diff {worst:.3g})")
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
