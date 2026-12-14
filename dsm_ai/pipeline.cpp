#include "pipeline.h"

#include <cmath>
#include <cstring>
#include <string>

extern "C" {
#include "lf_log.h"
#include "lf_time.h"
}

namespace lf {

namespace {
constexpr int kLmkSize = 256;
constexpr float kRoiScale = 1.5f;     // MediaPipe face landmark ROI: 1.5x the face box / landmark extent
constexpr float kDetMinScore = 0.5f;  // MediaPipe short-range min_score_thresh
constexpr float kDetIou = 0.3f;       // MediaPipe min_suppression_threshold
// Fit residual (cm) that still counts as a good fit, and the span over which face confidence falls to 0.
// Starting values; Task 4.6 checks them on recorded clips.
constexpr float kRmsGood = 0.6f, kRmsSpan = 0.9f;

void setup_net(ncnn::Net& n)
{
    n.opt.num_threads = 1;
    n.opt.use_vulkan_compute = false;
    n.opt.use_fp16_storage = false;
    n.opt.use_fp16_packed = false;
    n.opt.use_fp16_arithmetic = false;
    n.opt.use_bf16_storage = false;
}

int load(ncnn::Net& n, const std::string& base)
{
    setup_net(n);
    if (n.load_param((base + ".ncnn.param").c_str()) != 0 || n.load_model((base + ".ncnn.bin").c_str()) != 0) {
        LF_ERR("cannot load %s.ncnn.param/.bin", base.c_str());
        return -1;
    }
    return 0;
}

float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }
float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }
}  // namespace

int Pipeline::init(const char* models_dir, const lf_conf& c)
{
    const std::string d = models_dir;
    if (load(det_, d + "/face_detector") != 0 || load(lmk_, d + "/face_landmark") != 0) return -1;
    if (face_.load_obj((d + "/canonical_face_model.obj").c_str()) != 0) {
        LF_ERR("cannot load %s/canonical_face_model.obj (468 vertices)", models_dir);
        return -1;
    }
    bf_anchors(anchors_);
    det_in_.resize(3 * kBfInput * kBfInput);
    lmk_in_.resize(3 * kLmkSize * kLmkSize);
    gp_.eye_closed_max = c.eye_closed_max;
    gp_.iris_yaw_gain_deg = static_cast<float>(c.iris_yaw_gain_deg);
    gp_.iris_pitch_gain_deg = static_cast<float>(c.iris_pitch_gain_deg);
    gp_.road_yaw = static_cast<float>(c.zone_road_yaw_deg);
    gp_.road_pitch_up = static_cast<float>(c.zone_road_pitch_up_deg);
    gp_.road_pitch_down = static_cast<float>(c.zone_road_pitch_down_deg);
    gp_.cluster_pitch = static_cast<float>(c.zone_cluster_pitch_deg);
    gp_.mirror_yaw = static_cast<float>(c.zone_mirror_yaw_deg);
    presence_min_ = c.face_presence_min;
    cal_.reset(lf_ms_to_ns(static_cast<uint32_t>(c.calibration_ms)));
    return 0;
}

bool Pipeline::detect(const uint8_t* rgb, int w, int h, FrameDebug& dbg)
{
    const uint64_t t0 = lf_now_ns();
    const Affine L = letterbox(w, h, kBfInput);
    warp_rgb(rgb, w, h, L, det_in_.data(), kBfInput, kBfInput, 2.0f / 255.0f, -1.0f, Layout::CHW);  // [-1, 1]
    ncnn::Mat in(kBfInput, kBfInput, 3);
    for (int ch = 0; ch < 3; ++ch)
        std::memcpy(in.channel(ch), det_in_.data() + ch * kBfInput * kBfInput, sizeof(float) * kBfInput * kBfInput);
    ncnn::Extractor ex = det_.create_extractor();
    ncnn::Mat reg, cls;
    dbg.detected = true;
    if (ex.input("in0", in) != 0 || ex.extract("out0", reg) != 0 || ex.extract("out1", cls) != 0 ||
        reg.w * reg.h != kBfAnchors * kBfValues || reg.c != 1 || cls.w * cls.h != kBfAnchors || cls.c != 1) {
        LF_ERR("face detector inference failed");
        return false;
    }
    Detection det[kBfMaxDetections];
    const int n = bf_decode(static_cast<const float*>(reg.data), static_cast<const float*>(cls.data), anchors_,
                            kDetMinScore, kDetIou, det, kBfMaxDetections);
    dbg.detect_ms = static_cast<float>(lf_now_ns() - t0) / 1e6f;
    if (n == 0) return false;
    // The driver is the largest face (closest to the camera).
    int best = 0;
    for (int i = 1; i < n; ++i)
        if (det[i].w * det[i].h > det[best].w * det[best].h) best = i;
    roi_ = roi_from_detection(det[best], L, static_cast<float>(kBfInput), kRoiScale);
    return true;
}

bool Pipeline::landmarks(const uint8_t* rgb, int w, int h, FrameDebug& dbg)
{
    const uint64_t t0 = lf_now_ns();
    const Affine A = crop_square(roi_.cx, roi_.cy, roi_.size, roi_.angle, kLmkSize);
    warp_rgb(rgb, w, h, A, lmk_in_.data(), kLmkSize, kLmkSize, 1.0f / 255.0f, 0.0f, Layout::HWC);  // [0, 1]
    // NHWC input as ncnn Mat(w=3, h=256, c=256): one channel per image row (models/MODELS.md).
    ncnn::Mat in(3, kLmkSize, kLmkSize);
    for (int y = 0; y < kLmkSize; ++y)
        std::memcpy(in.channel(y), lmk_in_.data() + y * kLmkSize * 3, sizeof(float) * kLmkSize * 3);
    ncnn::Extractor ex = lmk_.create_extractor();
    ncnn::Mat pts, pres;
    if (ex.input("in0", in) != 0 || ex.extract("out0", pts) != 0 || ex.extract("out1", pres) != 0 ||
        pts.w * pts.h * pts.d * pts.c != kLandmarks * 3 || pts.c != 1 || pres.w < 1) {
        LF_ERR("landmark inference failed");
        return false;
    }
    dbg.presence = sigmoid(static_cast<const float*>(pres.data)[0]);
    dbg.landmark_ms = static_cast<float>(lf_now_ns() - t0) / 1e6f;
    dbg.roi = roi_;
    if (dbg.presence < presence_min_) return false;
    landmarks_to_image(static_cast<const float*>(pts.data), A, roi_.size / static_cast<float>(kLmkSize), lm_);
    return true;
}

void Pipeline::process(const uint8_t* rgb, int w, int h, uint64_t t_ns, lf_dsm_result& r, FrameDebug& dbg)
{
    std::memset(&dbg, 0, sizeof dbg);
    bool ok = false;
    if (tracking_) ok = landmarks(rgb, w, h, dbg);
    if (!ok) {  // not tracking, or the track was lost on this frame: detect and try once more
        tracking_ = false;
        if (detect(rgb, w, h, dbg)) ok = landmarks(rgb, w, h, dbg);
    }
    r.calibrating = cal_.done() ? 0 : 1;
    r.gaze_zone = LF_ZONE_UNKNOWN;
    if (!ok) {
        r.face_present = 0;
        r.face_conf = r.eye_conf = r.gaze_conf = 0;
        r.eye_open_left = r.eye_open_right = 0;
        r.yaw_deg = r.pitch_deg = r.roll_deg = r.gaze_yaw_deg = r.gaze_pitch_deg = 0;
        return;
    }
    tracking_ = true;
    roi_ = roi_from_landmarks(lm_, kRoiScale);  // crop for the next frame

    const HeadPose hp = fit_head_pose(face_, lm_, kMeshPoints);
    dbg.rms_cm = hp.rms_cm;
    const float fit_q = hp.ok ? clamp01(1.0f - (hp.rms_cm - kRmsGood) / kRmsSpan) : 0.0f;
    const float face_conf = dbg.presence * fit_q;
    const EyeResult eyes = measure_eyes(lm_, hp, cal_);
    if (!cal_.done() && face_conf >= 0.5f && cal_.add(t_ns, hp, eyes.iris_h, eyes.iris_v, eyes.aspect))
        LF_INFO("calibration done: yaw0 %.1f pitch0 %.1f iris %.3f/%.3f open aspect %.3f", cal_.yaw0, cal_.pitch0,
                cal_.iris_h0, cal_.iris_v0, cal_.open_aspect);
    const GazeResult g = estimate_gaze(hp, eyes, cal_, gp_, face_conf);

    r.face_present = 1;
    r.calibrating = cal_.done() ? 0 : 1;
    r.face_conf = face_conf;
    r.eye_open_left = eyes.open_left;
    r.eye_open_right = eyes.open_right;
    r.eye_conf = clamp01(eyes.conf * dbg.presence);
    r.yaw_deg = hp.yaw_deg - cal_.yaw0;
    r.pitch_deg = hp.pitch_deg - cal_.pitch0;
    r.roll_deg = hp.roll_deg;
    r.gaze_yaw_deg = g.yaw_deg;
    r.gaze_pitch_deg = g.pitch_deg;
    r.gaze_zone = g.zone;
    r.gaze_conf = g.conf;
}

}  // namespace lf
