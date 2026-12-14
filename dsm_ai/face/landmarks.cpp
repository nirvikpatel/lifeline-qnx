#include "landmarks.h"

#include <cmath>

#include "blazeface.h"

namespace lf {

namespace {
float dist(const P3& a, const P3& b) { return std::hypot(a.x - b.x, a.y - b.y); }
}  // namespace

EyeMeasure measure_eye(const P3* l, bool right)
{
    using namespace lm;
    const int outer = right ? kROuter : kLOuter, inner = right ? kRInner : kLInner;
    const int* up = right ? kRUp : kLUp;
    const int* lo = right ? kRLo : kLLo;
    const P3& iris = l[right ? kRIris : kLIris];
    // Corner axis from the image-left corner to the image-right corner (right eye: outer -> inner).
    const P3& a = right ? l[outer] : l[inner];
    const P3& b = right ? l[inner] : l[outer];
    EyeMeasure m{};
    m.width_px = dist(a, b);
    if (m.width_px < 1e-3f) return m;
    float lids = 0;
    for (int i = 0; i < 3; ++i) lids += dist(l[up[i]], l[lo[i]]);
    m.aspect = lids / (3.0f * m.width_px);
    const float ex = (b.x - a.x) / m.width_px, ey = (b.y - a.y) / m.width_px;  // unit corner axis
    const float mx = 0.5f * (a.x + b.x), my = 0.5f * (a.y + b.y);
    const float dx = iris.x - mx, dy = iris.y - my;
    m.iris_h = (dx * ex + dy * ey) / m.width_px;
    m.iris_v = (-dx * ey + dy * ex) / m.width_px;  // perpendicular, + = down for an upright face
    return m;
}

Roi roi_from_landmarks(const P3* l, float scale)
{
    const P3& r = l[lm::kROuter];
    const P3& q = l[lm::kLOuter];
    Roi roi{};
    roi.angle = std::atan2(q.y - r.y, q.x - r.x);
    const float co = std::cos(roi.angle), si = std::sin(roi.angle);
    // Bounding box of the mesh in the de-rotated frame.
    float u0 = 1e9f, u1 = -1e9f, v0 = 1e9f, v1 = -1e9f;
    for (int i = 0; i < kMeshPoints; ++i) {
        const float u = co * l[i].x + si * l[i].y, v = -si * l[i].x + co * l[i].y;
        u0 = u < u0 ? u : u0;
        u1 = u > u1 ? u : u1;
        v0 = v < v0 ? v : v0;
        v1 = v > v1 ? v : v1;
    }
    const float uc = 0.5f * (u0 + u1), vc = 0.5f * (v0 + v1);
    roi.cx = co * uc - si * vc;
    roi.cy = si * uc + co * vc;
    const float side = (u1 - u0) > (v1 - v0) ? (u1 - u0) : (v1 - v0);
    roi.size = side * scale;
    return roi;
}

Roi roi_from_detection(const Detection& d, const Affine& to_image, float model_size, float scale)
{
    auto map = [&](float nx, float ny, float& x, float& y) { to_image.apply(nx * model_size, ny * model_size, x, y); };
    float rx, ry, lx, ly, cx, cy;
    map(d.kp[2 * kRightEye], d.kp[2 * kRightEye + 1], rx, ry);
    map(d.kp[2 * kLeftEye], d.kp[2 * kLeftEye + 1], lx, ly);
    map(d.cx, d.cy, cx, cy);
    Roi roi{};
    roi.angle = std::atan2(ly - ry, lx - rx);
    roi.cx = cx;
    roi.cy = cy;
    const float px_per_unit = std::hypot(to_image.a, to_image.d) * model_size;  // letterbox scale
    const float side = (d.w > d.h ? d.w : d.h) * px_per_unit;
    roi.size = side * scale;
    return roi;
}

void landmarks_to_image(const float* raw, const Affine& m, float z_scale, P3* out)
{
    for (int i = 0; i < kLandmarks; ++i) {
        float x, y;
        m.apply(raw[3 * i], raw[3 * i + 1], x, y);
        out[i] = P3{x, y, raw[3 * i + 2] * z_scale};
    }
}

}  // namespace lf
