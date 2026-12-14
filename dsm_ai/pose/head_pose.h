// Head pose by a rigid (similarity) fit of the face mesh to the MediaPipe canonical face model, the approach of
// MediaPipe's face geometry module (Umeyama 1991, Eigen::umeyama). Pure code, unit-tested.
//
// Frames: the canonical model is right-handed with x toward the person's left (image right for a camera facing
// the person), y up, z out of the face toward the camera; units are centimetres. Image landmarks are converted
// to the same orientation (x, -y, -z).
// Angles: yaw > 0 = face turned toward the person's left (image right), pitch > 0 = face up, roll > 0 = eye
// line rotated counter-clockwise in the y-up frame as seen by the camera. R = Ry(yaw) * Rx(-pitch) * Rz(roll).
#pragma once

#include <vector>

#include "../face/landmarks.h"

namespace lf {

// Canonical points closer than this (cm, in the face plane) to an eye centre are left out of the fit.
constexpr float kEyeExclusionCm = 2.2f;

struct CanonicalFace {
    std::vector<P3> v;       // 468 vertices, cm
    std::vector<int> stable; // indices used for the rigid fit (eye regions excluded), set by load_obj
    // Returns 0, or -1 if the OBJ file cannot be read or does not have 468 vertices.
    int load_obj(const char* path);
};

struct HeadPose {
    float yaw_deg, pitch_deg, roll_deg;
    float scale;       // image pixels per cm
    float rms_cm;      // fit residual in canonical units (cm)
    bool ok;
};

// points: n image-frame landmarks (x right, y down, z toward camera negative), first n of the mesh.
HeadPose fit_head_pose(const CanonicalFace& model, const P3* points, int n);

// Builds image-frame points from the canonical model rotated by yaw/pitch/roll, scaled and translated (for tests).
void synth_face(const CanonicalFace& model, float yaw_deg, float pitch_deg, float roll_deg, float scale, float tx,
                float ty, P3* out);

}  // namespace lf
