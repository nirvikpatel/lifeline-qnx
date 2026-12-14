#include "blazeface.h"

#include <algorithm>
#include <cmath>

namespace lf {

void bf_anchors(Anchor* out)
{
    // SsdAnchorsCalculator with num_layers 4, strides {8, 16, 16, 16}, anchor_offset 0.5,
    // aspect_ratios {1.0} plus interpolated_scale_aspect_ratio 1.0 (2 anchors per cell), fixed_anchor_size.
    // Consecutive layers with the same stride share one grid, so the 16x16 grid has 2 anchors per cell and
    // the 8x8 grid has 3 x 2 = 6.
    const int strides[4] = {8, 16, 16, 16};
    int n = 0, layer = 0;
    while (layer < 4) {
        int last = layer, per_cell = 0;
        while (last < 4 && strides[last] == strides[layer]) {
            per_cell += 2;
            ++last;
        }
        const int grid = kBfInput / strides[layer];
        for (int y = 0; y < grid; ++y)
            for (int x = 0; x < grid; ++x)
                for (int k = 0; k < per_cell; ++k) {
                    out[n].cx = (static_cast<float>(x) + 0.5f) / static_cast<float>(grid);
                    out[n].cy = (static_cast<float>(y) + 0.5f) / static_cast<float>(grid);
                    ++n;
                }
        layer = last;
    }
}

float bf_iou(const Detection& a, const Detection& b)
{
    const float ax0 = a.cx - a.w / 2, ax1 = a.cx + a.w / 2, ay0 = a.cy - a.h / 2, ay1 = a.cy + a.h / 2;
    const float bx0 = b.cx - b.w / 2, bx1 = b.cx + b.w / 2, by0 = b.cy - b.h / 2, by1 = b.cy + b.h / 2;
    const float iw = std::min(ax1, bx1) - std::max(ax0, bx0), ih = std::min(ay1, by1) - std::max(ay0, by0);
    if (iw <= 0 || ih <= 0) return 0;
    const float inter = iw * ih, uni = a.w * a.h + b.w * b.h - inter;
    return uni > 0 ? inter / uni : 0;
}

int bf_decode(const float* regressors, const float* scores, const Anchor* anchors, float min_score,
              float iou_threshold, Detection* out, int max_out)
{
    // Candidates above the score threshold; a face produces a few dozen at most, keep the best 64.
    constexpr int kMaxCand = 64;
    Detection cand[kMaxCand];
    int nc = 0;
    const float scale = static_cast<float>(kBfInput);
    for (int i = 0; i < kBfAnchors; ++i) {
        const float raw = std::max(-100.0f, std::min(100.0f, scores[i]));
        const float s = 1.0f / (1.0f + std::exp(-raw));
        if (s < min_score) continue;
        Detection d;
        const float* r = regressors + i * kBfValues;
        d.score = s;
        d.cx = r[0] / scale + anchors[i].cx;
        d.cy = r[1] / scale + anchors[i].cy;
        d.w = r[2] / scale;
        d.h = r[3] / scale;
        for (int k = 0; k < kBfKeypoints; ++k) {
            d.kp[2 * k] = r[4 + 2 * k] / scale + anchors[i].cx;
            d.kp[2 * k + 1] = r[5 + 2 * k] / scale + anchors[i].cy;
        }
        if (d.w <= 0 || d.h <= 0) continue;
        if (nc < kMaxCand) {
            cand[nc++] = d;
        } else {  // replace the weakest candidate
            int worst = 0;
            for (int j = 1; j < kMaxCand; ++j)
                if (cand[j].score < cand[worst].score) worst = j;
            if (d.score > cand[worst].score) cand[worst] = d;
        }
    }
    std::sort(cand, cand + nc, [](const Detection& a, const Detection& b) { return a.score > b.score; });

    // Weighted NMS (MediaPipe NonMaxSuppressionCalculator, algorithm WEIGHTED): the top detection absorbs every
    // remaining one with IoU above the threshold; box and keypoints become the score-weighted mean, the score
    // stays the top score.
    bool used[kMaxCand] = {};
    int n = 0;
    for (int i = 0; i < nc && n < max_out; ++i) {
        if (used[i]) continue;
        Detection acc = cand[i];
        float wsum = cand[i].score;
        float sums[4 + 2 * kBfKeypoints];
        sums[0] = cand[i].cx * wsum;
        sums[1] = cand[i].cy * wsum;
        sums[2] = cand[i].w * wsum;
        sums[3] = cand[i].h * wsum;
        for (int k = 0; k < 2 * kBfKeypoints; ++k) sums[4 + k] = cand[i].kp[k] * wsum;
        used[i] = true;
        for (int j = i + 1; j < nc; ++j) {
            if (used[j] || bf_iou(cand[i], cand[j]) <= iou_threshold) continue;
            used[j] = true;
            const float w = cand[j].score;
            wsum += w;
            sums[0] += cand[j].cx * w;
            sums[1] += cand[j].cy * w;
            sums[2] += cand[j].w * w;
            sums[3] += cand[j].h * w;
            for (int k = 0; k < 2 * kBfKeypoints; ++k) sums[4 + k] += cand[j].kp[k] * w;
        }
        acc.cx = sums[0] / wsum;
        acc.cy = sums[1] / wsum;
        acc.w = sums[2] / wsum;
        acc.h = sums[3] / wsum;
        for (int k = 0; k < 2 * kBfKeypoints; ++k) acc.kp[k] = sums[4 + k] / wsum;
        out[n++] = acc;
    }
    return n;
}

}  // namespace lf
