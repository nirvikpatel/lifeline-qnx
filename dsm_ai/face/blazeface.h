// BlazeFace short-range post-processing: anchors, box and keypoint decoding, weighted non-maximum
// suppression. Parameters are those of MediaPipe's face_detection_short_range graph (128x128 input,
// SSD anchors with strides 8, 16, 16, 16, fixed anchor size, 2 anchors per cell; scales 128; weighted NMS
// with IoU 0.3; score = sigmoid(clip(raw, -100, 100)), minimum 0.5). Pure code, unit-tested.
#pragma once

#include <array>
#include <cstddef>

namespace lf {

constexpr int kBfInput = 128;
constexpr int kBfAnchors = 896;
constexpr int kBfValues = 16;  // box (4) + 6 keypoints (12)
constexpr int kBfKeypoints = 6;
constexpr int kBfMaxDetections = 16;

// Keypoints in MediaPipe order. "Right" is the person's right, which is on the image left for a camera
// facing the person.
enum BfKeypoint { kRightEye = 0, kLeftEye, kNoseTip, kMouth, kRightEar, kLeftEar };

struct Anchor {
    float cx, cy;  // normalised 0..1
};

struct Detection {
    float score;
    float cx, cy, w, h;               // normalised to the 128x128 input
    std::array<float, 2 * kBfKeypoints> kp;  // x0, y0, x1, y1, ...
};

// Fills all 896 anchors in model output order.
void bf_anchors(Anchor* out);

// Decodes raw regressors [896][16] and classificators [896] into detections with score >= min_score,
// applies weighted NMS and returns the count (at most max_out, highest score first).
int bf_decode(const float* regressors, const float* scores, const Anchor* anchors, float min_score,
              float iou_threshold, Detection* out, int max_out);

float bf_iou(const Detection& a, const Detection& b);

}  // namespace lf
