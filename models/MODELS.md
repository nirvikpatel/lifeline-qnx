# Models

The model files are not committed. `python tools/fetch_models.py` downloads them and checks each SHA-256;
`python tools/convert_models.py` writes the ncnn files that run on QNX. All models are Google's MediaPipe
models under Apache-2.0; the weights are © Google LLC and are not modified.

| File | Use | Source | SHA-256 |
|---|---|---|---|
| `face_landmark.onnx` | 478 3D face landmarks incl. iris, face presence logit. Input `[1,256,256,3]` NHWC RGB in [0,1] | ONNX conversion of MediaPipe `face_landmarks_detector.tflite`: https://huggingface.co/senty-au/face_landmarks_detector-ONNX (revision `337d58218b5b1cc597ca3c67360880b920f6ce7b`, `onnx/model.onnx`) | `7d6e82dee82a1dca5fbddb282b3cc74571833a530de317fc22ae325c3358beeb` |
| `face_detector.tflite` | BlazeFace short-range face detector (128x128) | `face_detector.tflite` inside the MediaPipe Face Landmarker bundle https://storage.googleapis.com/mediapipe-models/face_landmarker/face_landmarker/float16/1/face_landmarker.task (bundle SHA-256 `64184e229b263107bc2b804c6625db1341ff2bb731874b0bcc2fe6544e0bc9ff`) | `b4578f35940bf5a1a655214a1cce5cab13eba73c1297cd78e1a04c2380b0152f` |
| `canonical_face_model.obj` | 468-vertex canonical face for the head-pose fit | https://github.com/google-ai-edge/mediapipe, commit `6c5e473160a803e724cf461c0192978ad40bef9e`, `mediapipe/modules/face_geometry/data/canonical_face_model.obj` | `8bac80443397e113f41a8b565ea72c59390bc031d9defab289dba7bc0c54e618` |

The landmark ONNX file's own model card states it was converted with tf2onnx from the TFLite file with SHA-256
`c7d54204ce0448474c7f3fa9af494787c0965cbdd6f20fc72867e43046bd43d5`, which is the `face_landmarks_detector.tflite`
in the same bundle (checked 2026-12-02).

## ncnn conversion

`tools/convert_models.py` runs pnnx 20261020 with `fp16=0`, then:
- rewrites the three MediaPipe channel-padding `Pad` nodes, which pnnx leaves unconverted, as ncnn `Padding`
  layers (16, 32 and 64 zero channels appended);
- runs ncnn and onnxruntime on the same random input and fails if they differ. Result for
  `face_landmark`: max difference 4.3e-4 px on landmarks (range -39..203) and 5e-5 on the presence logit.

ncnn blob names: input `in0` (ncnn Mat w=3, h=256, c=256, i.e. one channel per image row), landmarks `out0`
(1434 floats, x/y/z per point in crop pixels), presence logit `out1`.

BlazeFace is not converted yet (Task 4.3): it needs a TFLite to ONNX step first.
