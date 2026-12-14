// MediaPipe face mesh landmark indices and the per-eye measurements derived from them. Pure code.
//
// "Right"/"left" are the person's. With the camera facing the driver, the person's right eye is on the image
// left. Landmarks are in image pixels: x right, y down, z (MediaPipe) smaller = closer to the camera, in the
// same pixel scale as x.
#pragma once

#include "../image/warp.h"

namespace lf {

constexpr int kLandmarks = 478;
constexpr int kMeshPoints = 468;  // without the 10 iris points

struct P3 {
    float x, y, z;
};

namespace lm {
// Right eye (image left): outer corner, inner corner, three upper/lower lid pairs.
constexpr int kROuter = 33, kRInner = 133;
constexpr int kRUp[3] = {160, 159, 158}, kRLo[3] = {144, 145, 153};
constexpr int kRIris = 468;  // iris centre; 469..472 around it
// Left eye (image right).
constexpr int kLOuter = 263, kLInner = 362;
constexpr int kLUp[3] = {387, 386, 385}, kLLo[3] = {373, 374, 380};
constexpr int kLIris = 473;  // 474..477 around it
}  // namespace lm

struct EyeMeasure {
    float aspect;   // mean lid distance / eye width (eye aspect ratio); about 0.25-0.35 open, < 0.1 closed
    float width_px; // corner to corner in image pixels
    float iris_h;   // iris offset from the eye centre along the corner axis / eye width, + = image right
    float iris_v;   // iris offset perpendicular to the corner axis / eye width, + = image down
};

// right = true for the person's right eye.
EyeMeasure measure_eye(const P3* l, bool right);

// Region of interest for the landmark model, as MediaPipe derives it from the previous landmarks: rotation
// from the eye corners (33 -> 263), centre and size from the landmark bounding box in the rotated frame,
// enlarged by `scale` (MediaPipe uses 1.5).
struct Roi {
    float cx, cy, size, angle;  // image pixels; angle = eye-line angle in image coordinates (radians)
};
Roi roi_from_landmarks(const P3* l, float scale);

// Region from a BlazeFace detection (normalised to the letterboxed 128x128 input, mapped back through
// `to_image`, the letterbox transform): rotation from the two eye keypoints, square of the box's larger side
// times `scale`.
struct Detection;
Roi roi_from_detection(const Detection& d, const Affine& to_image, float model_size, float scale);

// Landmark model output (crop pixels 0..crop_size, z in crop pixels) to image pixels.
void landmarks_to_image(const float* raw, const Affine& crop_to_image, float crop_size_px_to_image, P3* out);

}  // namespace lf
