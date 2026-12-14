// BlazeFace anchors, decoding and weighted NMS (Task 4.3).
#include <cmath>
#include <vector>

#include "../dsm_ai/face/blazeface.h"
#include "lf_test.h"

using namespace lf;

static Anchor A[kBfAnchors];

static void test_anchor_layout()
{
    bf_anchors(A);
    // 16x16 grid with 2 anchors per cell (512), then 8x8 with 6 per cell (384) = 896.
    CHECK_NEAR(A[0].cx, 0.5 / 16, 1e-6);
    CHECK_NEAR(A[1].cx, 0.5 / 16, 1e-6);   // second anchor of the same cell
    CHECK_NEAR(A[2].cx, 1.5 / 16, 1e-6);
    CHECK_NEAR(A[511].cx, 15.5 / 16, 1e-6);
    CHECK_NEAR(A[511].cy, 15.5 / 16, 1e-6);
    CHECK_NEAR(A[512].cx, 0.5 / 8, 1e-6);
    CHECK_NEAR(A[517].cx, 0.5 / 8, 1e-6);  // 6 anchors per 8x8 cell
    CHECK_NEAR(A[518].cx, 1.5 / 8, 1e-6);
    CHECK_NEAR(A[895].cy, 7.5 / 8, 1e-6);
}

static void put(std::vector<float>& reg, std::vector<float>& cls, int i, float dx, float dy, float w, float h,
                float logit)
{
    float* r = &reg[i * kBfValues];
    r[0] = dx;
    r[1] = dy;
    r[2] = w;
    r[3] = h;
    for (int k = 0; k < kBfKeypoints; ++k) {
        r[4 + 2 * k] = dx + static_cast<float>(k);
        r[5 + 2 * k] = dy;
    }
    cls[i] = logit;
}

static void test_decode_single()
{
    bf_anchors(A);
    std::vector<float> reg(kBfAnchors * kBfValues, 0.0f), cls(kBfAnchors, -20.0f);
    // Anchor 600 lies in the 8x8 grid; offsets are in input pixels (scale 128).
    put(reg, cls, 600, 6.4f, -3.2f, 32.0f, 40.0f, 2.0f);
    Detection d[4];
    const int n = bf_decode(reg.data(), cls.data(), A, 0.5f, 0.3f, d, 4);
    CHECK_INT(n, 1);
    CHECK_NEAR(d[0].score, 1.0 / (1.0 + std::exp(-2.0)), 1e-5);
    CHECK_NEAR(d[0].cx, A[600].cx + 6.4 / 128, 1e-6);
    CHECK_NEAR(d[0].cy, A[600].cy - 3.2 / 128, 1e-6);
    CHECK_NEAR(d[0].w, 32.0 / 128, 1e-6);
    CHECK_NEAR(d[0].h, 40.0 / 128, 1e-6);
    CHECK_NEAR(d[0].kp[2 * 2], A[600].cx + (6.4 + 2) / 128, 1e-6);  // keypoint 2 x
}

static void test_threshold_and_clip()
{
    bf_anchors(A);
    std::vector<float> reg(kBfAnchors * kBfValues, 0.0f), cls(kBfAnchors, -20.0f);
    put(reg, cls, 10, 0, 0, 20, 20, -0.1f);   // score 0.475 < 0.5: dropped
    put(reg, cls, 700, 0, 0, 20, 20, 1e9f);   // clipped to 100: score 1
    Detection d[4];
    const int n = bf_decode(reg.data(), cls.data(), A, 0.5f, 0.3f, d, 4);
    CHECK_INT(n, 1);
    CHECK_NEAR(d[0].score, 1.0, 1e-6);
}

static void test_weighted_nms()
{
    bf_anchors(A);
    std::vector<float> reg(kBfAnchors * kBfValues, 0.0f), cls(kBfAnchors, -20.0f);
    // Two overlapping boxes on neighbouring anchors of the same face, plus a separate face far away.
    put(reg, cls, 600, 0, 0, 40, 40, 3.0f);
    put(reg, cls, 601, 4, 0, 40, 40, 1.0f);
    put(reg, cls, 100, 0, 0, 16, 16, 2.0f);
    Detection d[4];
    const int n = bf_decode(reg.data(), cls.data(), A, 0.5f, 0.3f, d, 4);
    CHECK_INT(n, 2);
    const float s1 = 1.0f / (1.0f + std::exp(-3.0f)), s2 = 1.0f / (1.0f + std::exp(-1.0f));
    // Merged box: score-weighted mean centre; score stays the top score.
    CHECK_NEAR(d[0].score, s1, 1e-6);
    CHECK_NEAR(d[0].cx, A[600].cx + (s2 * 4.0f / 128.0f) / (s1 + s2), 1e-6);
    CHECK_NEAR(d[1].w, 16.0 / 128, 1e-6);
}

static void test_iou()
{
    Detection a{}, b{};
    a.cx = 0.5f; a.cy = 0.5f; a.w = 0.2f; a.h = 0.2f;
    b = a;
    CHECK_NEAR(bf_iou(a, b), 1.0, 1e-6);
    b.cx = 0.6f;  // half overlap: inter 0.1*0.2, union 0.06
    CHECK_NEAR(bf_iou(a, b), 0.02 / 0.06, 1e-5);
    b.cx = 0.9f;
    CHECK_NEAR(bf_iou(a, b), 0.0, 1e-9);
}

int main()
{
    RUN(test_anchor_layout);
    RUN(test_decode_single);
    RUN(test_threshold_and_clip);
    RUN(test_weighted_nms);
    RUN(test_iou);
    TEST_DONE("test_blazeface");
}
