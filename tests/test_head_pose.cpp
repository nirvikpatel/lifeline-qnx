// Head-pose fit recovers known rotations (Task 4.4). Uses the deployed models/canonical_face_model.obj.
#include <cmath>
#include <cstdlib>
#include <vector>

#include "../dsm_ai/pose/head_pose.h"
#include "lf_test.h"

using namespace lf;

static CanonicalFace g_face;

static void check_pose(float yaw, float pitch, float roll, float noise_px)
{
    std::vector<P3> pts(kMeshPoints);
    synth_face(g_face, yaw, pitch, roll, 12.0f, 320.0f, 240.0f, pts.data());
    unsigned seed = 7;
    for (auto& p : pts) {  // uniform noise in [-noise, noise]
        seed = seed * 1103515245u + 12345u;
        p.x += noise_px * ((seed >> 8 & 0xFFFF) / 32767.5f - 1.0f);
        seed = seed * 1103515245u + 12345u;
        p.y += noise_px * ((seed >> 8 & 0xFFFF) / 32767.5f - 1.0f);
    }
    const HeadPose hp = fit_head_pose(g_face, pts.data(), kMeshPoints);
    CHECK(hp.ok);
    CHECK_NEAR(hp.yaw_deg, yaw, 0.5);
    CHECK_NEAR(hp.pitch_deg, pitch, 0.5);
    CHECK_NEAR(hp.roll_deg, roll, 0.5);
    CHECK_NEAR(hp.scale, 12.0, 0.1);
    if (noise_px == 0) CHECK(hp.rms_cm < 1e-3f);
}

static void test_frontal() { check_pose(0, 0, 0, 0); }
static void test_yaw_left_and_right()
{
    check_pose(30, 0, 0, 0);   // looking toward the left mirror
    check_pose(-45, 0, 0, 0);  // looking far right
}
static void test_pitch_down_phone() { check_pose(0, -35, 0, 0); }
static void test_combined_with_noise()
{
    check_pose(20, -10, 5, 0.5f);
    check_pose(-15, 12, -8, 1.0f);
}

static void test_residual_grows_with_distortion()
{
    std::vector<P3> pts(kMeshPoints);
    synth_face(g_face, 0, 0, 0, 12.0f, 320, 240, pts.data());
    const HeadPose good = fit_head_pose(g_face, pts.data(), kMeshPoints);
    for (int i = 0; i < kMeshPoints; i += 3) pts[i].x += 12.0f * 2.0f;  // a third of the points off by 2 cm
    const HeadPose bad = fit_head_pose(g_face, pts.data(), kMeshPoints);
    CHECK(bad.rms_cm > 0.5f);
    CHECK(bad.rms_cm > good.rms_cm + 0.5f);
}

static void test_closing_eyes_does_not_tilt_head()
{
    // Move every eye-region point 0.5 cm down (closing lids, lowered gaze): the fitted pitch must stay put.
    std::vector<P3> pts(kMeshPoints);
    synth_face(g_face, 0, 0, 0, 12.0f, 320, 240, pts.data());
    int moved = 0;
    for (int i = 0; i < kMeshPoints; ++i) {
        bool stable = false;
        for (int s : g_face.stable) stable |= s == i;
        if (!stable) {
            pts[i].y += 12.0f * 0.5f;  // image y down
            moved++;
        }
    }
    const HeadPose hp = fit_head_pose(g_face, pts.data(), kMeshPoints);
    std::printf("  %d eye-region points moved, %zu points in the fit, pitch %.2f deg\n", moved, g_face.stable.size(),
                hp.pitch_deg);
    CHECK(moved > 30);
    CHECK(g_face.stable.size() > 350);
    CHECK_NEAR(hp.pitch_deg, 0.0, 0.01);
}

static void test_sign_convention()
{
    // Yaw > 0 turns the nose toward image right (the person's left): the nose tip (index 4) moves right of the
    // midpoint between the outer eye corners.
    std::vector<P3> pts(kMeshPoints);
    synth_face(g_face, 25, 0, 0, 12.0f, 320, 240, pts.data());
    CHECK(pts[4].x > 0.5f * (pts[33].x + pts[263].x));
    synth_face(g_face, 0, 20, 0, 12.0f, 320, 240, pts.data());  // pitch up: nose tip moves up (smaller y)
    std::vector<P3> flat(kMeshPoints);
    synth_face(g_face, 0, 0, 0, 12.0f, 320, 240, flat.data());
    CHECK(pts[4].y < flat[4].y);
}

int main()
{
    if (g_face.load_obj("models/canonical_face_model.obj") != 0) {
        std::fprintf(stderr, "cannot load models/canonical_face_model.obj (run from the deploy folder)\n");
        return 2;
    }
    RUN(test_frontal);
    RUN(test_yaw_left_and_right);
    RUN(test_pitch_down_phone);
    RUN(test_combined_with_noise);
    RUN(test_residual_grows_with_distortion);
    RUN(test_sign_convention);
    RUN(test_closing_eyes_does_not_tilt_head);
    TEST_DONE("test_head_pose");
}
