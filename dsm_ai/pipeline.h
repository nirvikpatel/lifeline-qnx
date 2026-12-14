// Per-frame driver-state pipeline: BlazeFace when tracking is lost, landmark model on a rotated crop, head
// pose, eyes, gaze, calibration. Owns the ncnn networks (1 thread, fp32).
#pragma once

#include <cstdint>
#include <vector>

#include <net.h>  // ncnn

#include "face/blazeface.h"
#include "face/landmarks.h"
#include "gaze/gaze.h"
#include "pose/head_pose.h"

extern "C" {
#include "lf_conf.h"
#include "lf_msg.h"
}

namespace lf {

struct FrameDebug {
    float presence, rms_cm, detect_ms, landmark_ms;
    bool detected;  // detector ran on this frame
    Roi roi;
};

class Pipeline {
public:
    // models_dir must contain face_detector.ncnn.*, face_landmark.ncnn.*, canonical_face_model.obj.
    // Returns 0, or -1 with a message logged.
    int init(const char* models_dir, const lf_conf& conf);

    // rgb: w*h*3 bytes. Fills every perception field of r (not hdr, frame_seq, timing).
    void process(const uint8_t* rgb, int w, int h, uint64_t t_ns, lf_dsm_result& r, FrameDebug& dbg);

    Calibration& calibration() { return cal_; }

private:
    bool detect(const uint8_t* rgb, int w, int h, FrameDebug& dbg);
    bool landmarks(const uint8_t* rgb, int w, int h, FrameDebug& dbg);

    ncnn::Net det_, lmk_;
    Anchor anchors_[kBfAnchors];
    CanonicalFace face_;
    Calibration cal_;
    GazeParams gp_{};
    float presence_min_ = 0.5f;
    bool tracking_ = false;
    Roi roi_{};
    std::vector<float> det_in_, lmk_in_;
    P3 lm_[kLandmarks];
};

}  // namespace lf
