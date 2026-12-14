// Eye openness, iris-based gaze, calibration and zone mapping (Requirements 3.1, 3.3, 3.4, 3.5). Pure code.
#pragma once

#include <cstdint>

#include "../face/landmarks.h"
#include "../pose/head_pose.h"

namespace lf {

struct GazeParams {
    float eye_closed_max;     // openness below this = closed (config eye_closed_max)
    float iris_yaw_gain_deg;  // eye yaw for a full-scale iris offset (kIrisFullScaleH)
    float iris_pitch_gain_deg;
    float road_yaw, road_pitch_up, road_pitch_down, cluster_pitch, mirror_yaw;  // degrees
};

// Iris offset (fraction of eye width) treated as "full scale" for the gains above.
constexpr float kIrisFullScaleH = 0.20f;
constexpr float kIrisFullScaleV = 0.12f;
// Eye aspect ratio assumed for an open eye until calibration has measured the driver's own.
constexpr float kDefaultOpenAspect = 0.28f;

// Calibration of the forward-road pose (Requirement 3.4): medians over the calibration period of head yaw,
// pitch, iris offsets and open-eye aspect ratio. Samples with the head turned far away are ignored.
class Calibration {
public:
    void reset(uint64_t duration_ns);
    // Returns true when calibration has just completed with this sample.
    bool add(uint64_t t_ns, const HeadPose& hp, float iris_h, float iris_v, float aspect);
    bool done() const { return done_; }
    // Use values saved by an earlier run (dsm_ai restarted by SLM must not recalibrate mid-drive).
    void restore(float yaw, float pitch, float ih, float iv, float aspect)
    {
        yaw0 = yaw;
        pitch0 = pitch;
        iris_h0 = ih;
        iris_v0 = iv;
        open_aspect = aspect;
        done_ = true;
    }
    uint64_t remaining_ns(uint64_t now_ns) const;

    float yaw0 = 0, pitch0 = 0, iris_h0 = 0, iris_v0 = 0, open_aspect = kDefaultOpenAspect;

private:
    static constexpr int kMax = 1024;
    float yaw_[kMax], pitch_[kMax], ih_[kMax], iv_[kMax], ar_[kMax];
    int n_ = 0;
    uint64_t start_ns_ = 0, duration_ns_ = 0;
    bool done_ = false;
};

struct EyeResult {
    float open_left, open_right;  // 0 closed .. 1 open (relative to the calibrated open eye)
    float conf;                   // 0..1
    float iris_h, iris_v;         // mean of the reliable eyes
    float aspect;                 // raw eye aspect ratio, mean of the reliable eyes (for calibration)
    bool left_ok, right_ok;
};

// Openness and confidence for both eyes. The eye on the far side of a turned head is foreshortened and is
// given low confidence; tiny eyes (far from the camera) too.
EyeResult measure_eyes(const P3* lm, const HeadPose& hp, const Calibration& cal);

struct GazeResult {
    float yaw_deg, pitch_deg;  // relative to the calibrated forward gaze
    uint8_t zone;              // lf_gaze_zone
    float conf;
};

// Gaze = head pose + eye-in-head angle from the iris; when the eyes are not reliable, head pose only (degraded
// head-only estimate, lower confidence).
GazeResult estimate_gaze(const HeadPose& hp, const EyeResult& eyes, const Calibration& cal, const GazeParams& p,
                         float face_conf);

// Zone for a gaze direction relative to forward (left-hand-drive car, camera in front of the driver).
uint8_t gaze_zone(float yaw_deg, float pitch_deg, const GazeParams& p);

}  // namespace lf
