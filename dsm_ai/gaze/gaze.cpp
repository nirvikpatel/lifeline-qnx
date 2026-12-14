#include "gaze.h"

#include <algorithm>
#include <cmath>

extern "C" {
#include "lf_msg.h"
}

namespace lf {

namespace {
float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

float median(float* v, int n)
{
    std::nth_element(v, v + n / 2, v + n);
    return v[n / 2];
}
}  // namespace

void Calibration::reset(uint64_t duration_ns)
{
    n_ = 0;
    start_ns_ = 0;
    duration_ns_ = duration_ns;
    done_ = false;
    yaw0 = pitch0 = iris_h0 = iris_v0 = 0;
    open_aspect = kDefaultOpenAspect;
}

uint64_t Calibration::remaining_ns(uint64_t now_ns) const
{
    if (done_) return 0;
    if (start_ns_ == 0) return duration_ns_;
    const uint64_t el = now_ns > start_ns_ ? now_ns - start_ns_ : 0;
    return el >= duration_ns_ ? 0 : duration_ns_ - el;
}

bool Calibration::add(uint64_t t_ns, const HeadPose& hp, float iris_h, float iris_v, float aspect)
{
    if (done_ || !hp.ok) return false;
    if (start_ns_ == 0) start_ns_ = t_ns;
    // Far glances during calibration are not the forward pose.
    if (std::fabs(hp.yaw_deg) < 30 && std::fabs(hp.pitch_deg) < 30 && n_ < kMax) {
        yaw_[n_] = hp.yaw_deg;
        pitch_[n_] = hp.pitch_deg;
        ih_[n_] = iris_h;
        iv_[n_] = iris_v;
        ar_[n_] = aspect;
        ++n_;
    }
    if (t_ns - start_ns_ < duration_ns_ || n_ < 30) return false;
    yaw0 = median(yaw_, n_);
    pitch0 = median(pitch_, n_);
    iris_h0 = median(ih_, n_);
    iris_v0 = median(iv_, n_);
    // Eyes are open most of the time while driving: the 75th percentile is the open-eye aspect ratio even with
    // some blinks in the samples.
    std::nth_element(ar_, ar_ + (3 * n_) / 4, ar_ + n_);
    open_aspect = std::max(0.12f, ar_[(3 * n_) / 4]);
    done_ = true;
    return true;
}

EyeResult measure_eyes(const P3* lm, const HeadPose& hp, const Calibration& cal)
{
    const EyeMeasure r = measure_eye(lm, true), l = measure_eye(lm, false);
    EyeResult e{};
    e.open_right = clamp01(r.aspect / cal.open_aspect);
    e.open_left = clamp01(l.aspect / cal.open_aspect);
    // Size: an eye under about 8 px wide cannot be measured; full confidence from 18 px.
    const float size_r = clamp01((r.width_px - 8.0f) / 10.0f), size_l = clamp01((l.width_px - 8.0f) / 10.0f);
    // Yaw > 0 turns the face toward the person's left, so the right eye becomes the far eye.
    const float yaw = hp.yaw_deg - cal.yaw0;
    const float vis_r = clamp01(1.0f - (yaw - 25.0f) / 20.0f), vis_l = clamp01(1.0f - (-yaw - 25.0f) / 20.0f);
    const float pitch = hp.pitch_deg - cal.pitch0;
    const float pitch_ok = clamp01(1.0f - (std::fabs(pitch) - 25.0f) / 15.0f);
    const float cr = size_r * vis_r * pitch_ok, cl = size_l * vis_l * pitch_ok;
    e.right_ok = cr >= 0.5f;
    e.left_ok = cl >= 0.5f;
    e.conf = std::max(cr, cl);
    // Use only the reliable eye(s); with one reliable eye report its openness for both.
    if (e.right_ok && !e.left_ok) e.open_left = e.open_right;
    if (e.left_ok && !e.right_ok) e.open_right = e.open_left;
    float wsum = cr + cl;
    if (wsum > 0) {
        e.iris_h = (r.iris_h * cr + l.iris_h * cl) / wsum;
        e.iris_v = (r.iris_v * cr + l.iris_v * cl) / wsum;
        e.aspect = (r.aspect * cr + l.aspect * cl) / wsum;
    }
    return e;
}

uint8_t gaze_zone(float yaw, float pitch, const GazeParams& p)
{
    if (pitch <= -p.cluster_pitch) return LF_ZONE_LAP_PHONE;
    if (yaw >= p.mirror_yaw) return LF_ZONE_MIRROR_LEFT;
    if (yaw <= -p.mirror_yaw) return LF_ZONE_MIRROR_RIGHT;
    const bool straight = std::fabs(yaw) <= p.road_yaw;
    if (straight && pitch <= p.road_pitch_up && pitch >= -p.road_pitch_down) return LF_ZONE_ROAD;
    if (straight && pitch < -p.road_pitch_down) return LF_ZONE_CLUSTER;
    if (yaw < -p.road_yaw && pitch < -p.road_pitch_down) return LF_ZONE_INFOTAINMENT;  // centre console, driver's right
    return LF_ZONE_OTHER;
}

GazeResult estimate_gaze(const HeadPose& hp, const EyeResult& eyes, const Calibration& cal, const GazeParams& p,
                         float face_conf)
{
    GazeResult g{};
    const float head_yaw = hp.yaw_deg - cal.yaw0, head_pitch = hp.pitch_deg - cal.pitch0;
    const bool eyes_ok = eyes.left_ok || eyes.right_ok;
    // Closed eyes have no visible iris; gaze is then head-only too.
    const bool iris_ok = eyes_ok && 0.5f * (eyes.open_left + eyes.open_right) > p.eye_closed_max;
    float eye_yaw = 0, eye_pitch = 0;
    if (iris_ok) {
        // Image right (+iris_h) is the person's left (+yaw); image down (+iris_v) is looking down (-pitch).
        eye_yaw = p.iris_yaw_gain_deg * (eyes.iris_h - cal.iris_h0) / kIrisFullScaleH;
        eye_pitch = -p.iris_pitch_gain_deg * (eyes.iris_v - cal.iris_v0) / kIrisFullScaleV;
        // With the head turned far, perspective shifts the iris vertically within the eye (pose check 2026-12-03:
        // +24 deg false "look up" at 37 deg yaw), so the vertical eye term fades out between 20 and 40 deg yaw.
        // The horizontal term is exaggerated the same way (foreshortened eye: pose check 2026-12-07 read
        // gaze yaw -103 deg at head yaw -36 deg), so it fades out over the same range.
        const float side_fade = clamp01(1.0f - (std::fabs(head_yaw) - 20.0f) / 20.0f);
        eye_pitch *= side_fade;
        eye_yaw *= side_fade;
        eye_yaw = std::max(-1.5f * p.iris_yaw_gain_deg, std::min(1.5f * p.iris_yaw_gain_deg, eye_yaw));
        eye_pitch = std::max(-1.5f * p.iris_pitch_gain_deg, std::min(1.5f * p.iris_pitch_gain_deg, eye_pitch));
    }
    g.yaw_deg = head_yaw + eye_yaw;
    g.pitch_deg = head_pitch + eye_pitch;
    g.zone = gaze_zone(g.yaw_deg, g.pitch_deg, p);
    // Confidence: face confidence, reduced to 0.8x for a head-only estimate and further when the eye angle is at
    // the clamp (head and iris disagree with a plausible eye-in-head rotation).
    float c = face_conf * (iris_ok ? eyes.conf : 0.8f);
    if (iris_ok && (std::fabs(eye_yaw) >= 1.5f * p.iris_yaw_gain_deg || std::fabs(eye_pitch) >= 1.5f * p.iris_pitch_gain_deg))
        c *= 0.6f;
    g.conf = clamp01(c);
    return g;
}

}  // namespace lf
