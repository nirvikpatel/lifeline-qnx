// Bilinear affine warp from an RGB24 image to a float model input (the method of OpenCV warpAffine with
// INTER_LINEAR and a constant 0 border). Pure code, no QNX or ncnn calls; unit-tested in tests/test_warp.cpp.
#pragma once

#include <cstdint>

namespace lf {

// Maps destination pixel centres to source coordinates: sx = a*x + b*y + c, sy = d*x + e*y + f.
// Pixel (i, j) has its centre at (i + 0.5, j + 0.5) in both images.
struct Affine {
    float a = 1, b = 0, c = 0;
    float d = 0, e = 1, f = 0;

    void apply(float x, float y, float& sx, float& sy) const
    {
        sx = a * x + b * y + c;
        sy = d * x + e * y + f;
    }
};

// Destination square of side `dst_size` covering a source square of side `size` centred at (cx, cy) and
// rotated by `angle` radians (counter-clockwise in image coordinates with y down means the face's eye line
// is rotated by -angle). x_dst = 0 maps to the left edge of the square.
Affine crop_square(float cx, float cy, float size, float angle, int dst_size);

// Whole source image scaled to fit dst_size x dst_size with zero padding (letterbox), as MediaPipe feeds the
// face detector. Returns the dst -> src mapping.
Affine letterbox(int src_w, int src_h, int dst_size);

enum class Layout { HWC, CHW };

// dst gets dst_w*dst_h*3 floats: channel value = pixel * scale + offset (pixels outside the source are 0
// before scaling, i.e. `offset`). RGB order is kept.
void warp_rgb(const uint8_t* src, int src_w, int src_h, const Affine& m, float* dst, int dst_w, int dst_h,
              float scale, float offset, Layout layout);

}  // namespace lf
