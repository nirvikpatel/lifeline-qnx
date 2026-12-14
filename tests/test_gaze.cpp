// Gaze zones, iris-based gaze, eye confidence and calibration (Tasks 4.4 and 4.5).
#include <cmath>
#include <vector>

#include "../dsm_ai/gaze/gaze.h"
#include "lf_test.h"

extern "C" {
#include "lf_msg.h"
}

using namespace lf;

static GazeParams params()
{
    GazeParams p{};
    p.eye_closed_max = 0.35f;
    p.iris_yaw_gain_deg = 45;
    p.iris_pitch_gain_deg = 30;
    p.road_yaw = 15;
    p.road_pitch_up = 10;
    p.road_pitch_down = 12;
    p.cluster_pitch = 25;
    p.mirror_yaw = 35;
    return p;
}

static void test_zones()
{
    const GazeParams p = params();
    CHECK_INT(gaze_zone(0, 0, p), LF_ZONE_ROAD);
    CHECK_INT(gaze_zone(14, 9, p), LF_ZONE_ROAD);
    CHECK_INT(gaze_zone(0, -18, p), LF_ZONE_CLUSTER);
    CHECK_INT(gaze_zone(5, -40, p), LF_ZONE_LAP_PHONE);
    CHECK_INT(gaze_zone(-30, -40, p), LF_ZONE_LAP_PHONE);   // looking down wins over sideways
    CHECK_INT(gaze_zone(40, 0, p), LF_ZONE_MIRROR_LEFT);
    CHECK_INT(gaze_zone(-40, 0, p), LF_ZONE_MIRROR_RIGHT);
    CHECK_INT(gaze_zone(-25, -18, p), LF_ZONE_INFOTAINMENT);
    CHECK_INT(gaze_zone(0, 20, p), LF_ZONE_OTHER);
}

// Minimal landmark set: two eyes with given aspect ratios and iris offsets (everything else at 0).
static std::vector<P3> eyes(float aspect, float iris_h, float width_px)
{
    std::vector<P3> l(kLandmarks, P3{0, 0, 0});
    auto eye = [&](float cx, int a_idx, int b_idx, const int* up, const int* lo, int iris) {
        l[a_idx] = P3{cx - width_px / 2, 100, 0};
        l[b_idx] = P3{cx + width_px / 2, 100, 0};
        for (int i = 0; i < 3; ++i) {
            l[up[i]] = P3{cx, 100 - aspect * width_px / 2, 0};
            l[lo[i]] = P3{cx, 100 + aspect * width_px / 2, 0};
        }
        l[iris] = P3{cx + iris_h * width_px, 100, 0};
    };
    eye(100, lm::kROuter, lm::kRInner, lm::kRUp, lm::kRLo, lm::kRIris);  // right eye on the image left
    eye(160, lm::kLInner, lm::kLOuter, lm::kLUp, lm::kLLo, lm::kLIris);
    return l;
}

static void test_eye_openness_and_conf()
{
    Calibration cal;
    cal.restore(0, 0, 0, 0, 0.30f);
    HeadPose hp{};
    hp.ok = true;
    auto l = eyes(0.30f, 0, 30);
    EyeResult e = measure_eyes(l.data(), hp, cal);
    CHECK_NEAR(e.open_left, 1.0, 1e-3);
    CHECK_NEAR(e.open_right, 1.0, 1e-3);
    CHECK(e.conf > 0.9f);
    l = eyes(0.06f, 0, 30);
    e = measure_eyes(l.data(), hp, cal);
    CHECK(e.open_left < 0.35f);
    // Tiny eyes (far away) are not reliable.
    l = eyes(0.30f, 0, 6);
    e = measure_eyes(l.data(), hp, cal);
    CHECK(e.conf < 0.1f);
    // Head turned 50 degrees to the left: the right eye is foreshortened and dropped, the left one is used.
    l = eyes(0.30f, 0, 30);
    hp.yaw_deg = 50;
    e = measure_eyes(l.data(), hp, cal);
    CHECK(!e.right_ok);
    CHECK(e.left_ok);  // the near eye stays usable
    CHECK_NEAR(e.open_right, e.open_left, 1e-6);  // reported from the usable eye
}

static void test_lizard_glance()
{
    // Head straight, eyes turned down to a phone: iris moves down -> gaze pitch well below the road zone.
    const GazeParams p = params();
    Calibration cal;
    cal.restore(0, 0, 0, 0, 0.30f);
    HeadPose hp{};
    hp.ok = true;
    EyeResult e{};
    e.open_left = e.open_right = 0.8f;
    e.conf = 1.0f;
    e.left_ok = e.right_ok = true;
    e.iris_v = 0.12f;  // full-scale down
    GazeResult g = estimate_gaze(hp, e, cal, p, 1.0f);
    CHECK_NEAR(g.pitch_deg, -30.0, 1e-3);
    CHECK_INT(g.zone, LF_ZONE_LAP_PHONE);
    CHECK(g.conf > 0.9f);
    // Same with closed eyes: head-only estimate (forward road) with reduced confidence.
    e.open_left = e.open_right = 0.1f;
    g = estimate_gaze(hp, e, cal, p, 1.0f);
    CHECK_INT(g.zone, LF_ZONE_ROAD);
    CHECK_NEAR(g.conf, 0.8, 1e-6);
}

static void test_iris_fades_with_head_turned_far()
{
    // Head turned 36 deg right with the iris at a corner (foreshortened eye): the eye term is mostly dropped,
    // so gaze stays near the head direction instead of -100 deg (pose check 2026-12-07).
    const GazeParams p = params();
    Calibration cal;
    cal.restore(0, 0, 0, 0, 0.30f);
    HeadPose hp{};
    hp.ok = true;
    hp.yaw_deg = -36;
    EyeResult e{};
    e.open_left = e.open_right = 1.0f;
    e.conf = 1.0f;
    e.left_ok = e.right_ok = true;
    e.iris_h = -0.30f;  // 1.5x full scale toward the person's right
    GazeResult g = estimate_gaze(hp, e, cal, p, 1.0f);
    CHECK(g.yaw_deg < -36.0f && g.yaw_deg > -50.0f);
    CHECK_INT(g.zone, LF_ZONE_MIRROR_RIGHT);
    // With the head near straight the full eye term applies.
    hp.yaw_deg = -10;
    e.iris_h = -0.10f;
    g = estimate_gaze(hp, e, cal, p, 1.0f);
    CHECK_NEAR(g.yaw_deg, -10.0 - 22.5, 1e-3);
}

static void test_owl_glance_head_only()
{
    const GazeParams p = params();
    Calibration cal;
    cal.restore(2, -5, 0, 0, 0.30f);  // driver's forward pose is yaw 2, pitch -5
    HeadPose hp{};
    hp.ok = true;
    hp.yaw_deg = 2;
    hp.pitch_deg = -5 - 40;  // head down 40 degrees from forward
    EyeResult e{};          // eyes unreliable (degraded)
    GazeResult g = estimate_gaze(hp, e, cal, p, 0.9f);
    CHECK_NEAR(g.pitch_deg, -40.0, 1e-4);
    CHECK_INT(g.zone, LF_ZONE_LAP_PHONE);
    CHECK_NEAR(g.conf, 0.72, 1e-5);
}

static void test_calibration_medians()
{
    Calibration cal;
    cal.reset(30ull * 1000000000ull);
    HeadPose hp{};
    hp.ok = true;
    uint64_t t = 1000000000ull;
    bool done = false;
    for (int i = 0; i < 600 && !done; ++i, t += 66666666ull) {  // 30 s at 15 fps needs 451 samples
        hp.yaw_deg = (i % 10 == 0) ? 60.0f : 4.0f;  // 10% far glances: ignored
        hp.pitch_deg = -6.0f;
        done = cal.add(t, hp, 0.02f, -0.01f, (i % 20 == 0) ? 0.05f : 0.31f);  // a few blinks
        if (!done) CHECK(cal.remaining_ns(t) > 0);
    }
    CHECK(done);
    CHECK(cal.done());
    CHECK_NEAR(cal.yaw0, 4.0, 1e-6);
    CHECK_NEAR(cal.pitch0, -6.0, 1e-6);
    CHECK_NEAR(cal.iris_h0, 0.02, 1e-6);
    CHECK_NEAR(cal.open_aspect, 0.31, 1e-6);
}

int main()
{
    RUN(test_zones);
    RUN(test_eye_openness_and_conf);
    RUN(test_lizard_glance);
    RUN(test_iris_fades_with_head_turned_far);
    RUN(test_owl_glance_head_only);
    RUN(test_calibration_medians);
    TEST_DONE("test_gaze");
}
