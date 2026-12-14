#include "warp.h"

#include <cmath>

namespace lf {

Affine crop_square(float cx, float cy, float size, float angle, int dst_size)
{
    // dst (x, y) -> unit coords u = x / dst_size - 0.5 (range -0.5..0.5), then rotate by angle and scale.
    const float s = size / static_cast<float>(dst_size);
    const float co = std::cos(angle), si = std::sin(angle);
    Affine m;
    m.a = s * co;
    m.b = -s * si;
    m.d = s * si;
    m.e = s * co;
    const float h = 0.5f * static_cast<float>(dst_size);
    m.c = cx - (m.a * h + m.b * h);
    m.f = cy - (m.d * h + m.e * h);
    return m;
}

Affine letterbox(int src_w, int src_h, int dst_size)
{
    const float long_side = static_cast<float>(src_w > src_h ? src_w : src_h);
    const float s = long_side / static_cast<float>(dst_size);  // source pixels per destination pixel
    Affine m;
    m.a = s;
    m.e = s;
    m.c = 0.5f * (static_cast<float>(src_w) - long_side);
    m.f = 0.5f * (static_cast<float>(src_h) - long_side);
    return m;
}

void warp_rgb(const uint8_t* src, int src_w, int src_h, const Affine& m, float* dst, int dst_w, int dst_h,
              float scale, float offset, Layout layout)
{
    const int plane = dst_w * dst_h;
    for (int y = 0; y < dst_h; ++y) {
        for (int x = 0; x < dst_w; ++x) {
            float sx, sy;
            m.apply(static_cast<float>(x) + 0.5f, static_cast<float>(y) + 0.5f, sx, sy);
            // Bilinear between the four source pixel centres around (sx, sy).
            const float fx = sx - 0.5f, fy = sy - 0.5f;
            const int x0 = static_cast<int>(std::floor(fx)), y0 = static_cast<int>(std::floor(fy));
            const float wx = fx - static_cast<float>(x0), wy = fy - static_cast<float>(y0);
            float acc[3] = {0, 0, 0};
            for (int k = 0; k < 4; ++k) {
                const int px = x0 + (k & 1), py = y0 + (k >> 1);
                if (px < 0 || py < 0 || px >= src_w || py >= src_h) continue;  // constant 0 border
                const float w = ((k & 1) ? wx : 1.0f - wx) * ((k >> 1) ? wy : 1.0f - wy);
                const uint8_t* p = src + (static_cast<long>(py) * src_w + px) * 3;
                acc[0] += w * p[0];
                acc[1] += w * p[1];
                acc[2] += w * p[2];
            }
            for (int ch = 0; ch < 3; ++ch) {
                const float v = acc[ch] * scale + offset;
                if (layout == Layout::HWC)
                    dst[(y * dst_w + x) * 3 + ch] = v;
                else
                    dst[ch * plane + y * dst_w + x] = v;
            }
        }
    }
}

}  // namespace lf
