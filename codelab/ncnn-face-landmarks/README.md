# Run a MediaPipe face landmark model on QNX 8.0 with ncnn

Files for the QNX codelab of the same name. The codelab converts Google's MediaPipe face landmark model
(478 points) from TFLite to ONNX to ncnn, checks every step against a reference runtime, cross-compiles ncnn
for QNX OS 8.0 x86_64 with the QNX SDP, and runs the model from a small C++ program on a QNX VM. The QNX result
is then compared with the PC, landmark by landmark.

| File | What it does |
|---|---|
| `requirements.txt` | Pinned PC-side Python tools (tf2onnx, LiteRT, onnxruntime, ncnn, CMake, Ninja) |
| `get_files.py` | Downloads the MediaPipe bundle, a public-domain test photo and the pnnx converter; checks each SHA-256 |
| `make_input.py` | Cuts the 256 x 256 face crop and writes it as the model's raw input (`work/input.bin`) |
| `convert.py` | `onnx`, `ncnn`, `fix`, `check`: convert and check the model step by step |
| `ncnn-options.cmake`, `ncnn-layers.cmake` | How ncnn 20261020 is built for QNX (static, no Vulkan, no OpenMP, 24 of 110 layers) |
| `qnx-x86_64.cmake`, `qnx-post-project.cmake` | CMake toolchain file for QNX OS 8.0 x86_64 with qcc/q++ |
| `face_landmarks.cpp`, `CMakeLists.txt` | The program that runs on QNX: loads the model, times 100 inferences, writes the landmarks |
| `compare.py` | Compares the QNX output with onnxruntime on the PC and draws the landmarks |
| `sdp-env.ps1` | Loads the QNX SDP environment into PowerShell |
| `run_all.ps1` | Windows: runs every step of the codelab against a QNX target and logs it to `work/run_all.log` |

Quick start on Windows, from this folder (path without spaces), with QNX OS 8.0 running in a VM:

```powershell
.\run_all.ps1 -Target <qnx-ip>
```

Everything the scripts download or build goes into `work/` and `.venv/` (both ignored by git).

Model: MediaPipe Face Landmarker, Apache-2.0, © Google LLC. Test photo: NASA official portrait of JAXA astronaut
Kimiya Yui, public domain. ncnn and pnnx: BSD-3-Clause, © Tencent.
