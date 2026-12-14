#include "head_pose.h"

#include <cmath>
#include <cstdio>

#include <Eigen/Dense>
#include <Eigen/Geometry>

namespace lf {

namespace {
constexpr double kRadToDeg = 57.29577951308232;

// R = Ry(yaw) * Rx(-pitch) * Rz(roll) in the y-up frame: yaw about y (toward +x = person's left), pitch about x
// (nose up), roll about z.
Eigen::Matrix3d rotation(double yaw, double pitch, double roll)
{
    return (Eigen::AngleAxisd(yaw, Eigen::Vector3d::UnitY()) * Eigen::AngleAxisd(-pitch, Eigen::Vector3d::UnitX()) *
            Eigen::AngleAxisd(roll, Eigen::Vector3d::UnitZ()))
        .toRotationMatrix();
}
}  // namespace

int CanonicalFace::load_obj(const char* path)
{
    v.clear();
    FILE* f = std::fopen(path, "r");
    if (!f) return -1;
    char line[256];
    while (std::fgets(line, sizeof line, f)) {
        P3 p;
        if (line[0] == 'v' && line[1] == ' ' && std::sscanf(line + 2, "%f %f %f", &p.x, &p.y, &p.z) == 3) v.push_back(p);
    }
    std::fclose(f);
    if (v.size() != static_cast<size_t>(kMeshPoints)) return -1;
    // Rigid-fit points: leave out the eye regions (lids and the area around them move when the eyes close or
    // look down, which tilted the fitted head by up to 18 deg in the pose checks of 2026-12-03). MediaPipe's
    // face geometry module likewise fits with a weighted subset of stable points.
    stable.clear();
    const P3 eyes[2] = {{0.5f * (v[33].x + v[133].x), 0.5f * (v[33].y + v[133].y), 0.5f * (v[33].z + v[133].z)},
                        {0.5f * (v[263].x + v[362].x), 0.5f * (v[263].y + v[362].y), 0.5f * (v[263].z + v[362].z)}};
    for (int i = 0; i < kMeshPoints; ++i) {
        bool near_eye = false;
        for (const P3& e : eyes)
            near_eye |= std::hypot(v[i].x - e.x, v[i].y - e.y) < kEyeExclusionCm;
        if (!near_eye) stable.push_back(i);
    }
    return 0;
}

HeadPose fit_head_pose(const CanonicalFace& model, const P3* points, int n)
{
    HeadPose hp{};
    if (n > static_cast<int>(model.v.size()) || n < 4) return hp;
    // Use the stable subset when the full mesh is given (the normal case); otherwise the first n points.
    std::vector<int> all;
    const std::vector<int>* idx = &model.stable;
    if (n != kMeshPoints || model.stable.empty()) {
        all.resize(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) all[static_cast<size_t>(i)] = i;
        idx = &all;
    }
    const int m = static_cast<int>(idx->size());
    Eigen::Matrix3Xd src(3, m), dst(3, m);
    for (int k = 0; k < m; ++k) {
        const int i = (*idx)[static_cast<size_t>(k)];
        src.col(k) << model.v[i].x, model.v[i].y, model.v[i].z;
        dst.col(k) << points[i].x, -points[i].y, -points[i].z;  // image frame -> y up, z toward camera
    }
    n = m;
    const Eigen::Matrix4d T = Eigen::umeyama(src, dst, true);
    const Eigen::Matrix3d sR = T.topLeftCorner<3, 3>();
    const double s = std::cbrt(sR.determinant());
    if (!(s > 0)) return hp;
    const Eigen::Matrix3d R = sR / s;

    // Residual in canonical units.
    const Eigen::Matrix3Xd fitted = (sR * src).colwise() + T.topRightCorner<3, 1>();
    hp.rms_cm = static_cast<float>(std::sqrt((fitted - dst).squaredNorm() / n) / s);
    hp.scale = static_cast<float>(s);

    // Forward axis of the face (canonical +z) gives yaw and pitch; the eye-line axis (canonical +x) gives roll.
    const Eigen::Vector3d f = R.col(2), x = R.col(0);
    hp.yaw_deg = static_cast<float>(std::atan2(f.x(), f.z()) * kRadToDeg);
    hp.pitch_deg = static_cast<float>(std::atan2(f.y(), std::hypot(f.x(), f.z())) * kRadToDeg);
    // Roll: angle of the eye line after removing yaw and pitch.
    const Eigen::Matrix3d R0 = rotation(hp.yaw_deg / kRadToDeg, hp.pitch_deg / kRadToDeg, 0.0);
    const Eigen::Vector3d xr = R0.transpose() * x;
    hp.roll_deg = static_cast<float>(std::atan2(xr.y(), xr.x()) * kRadToDeg);
    hp.ok = true;
    return hp;
}

void synth_face(const CanonicalFace& model, float yaw_deg, float pitch_deg, float roll_deg, float scale, float tx,
                float ty, P3* out)
{
    const Eigen::Matrix3d R = rotation(yaw_deg / kRadToDeg, pitch_deg / kRadToDeg, roll_deg / kRadToDeg);
    for (size_t i = 0; i < model.v.size(); ++i) {
        const Eigen::Vector3d p = scale * (R * Eigen::Vector3d(model.v[i].x, model.v[i].y, model.v[i].z));
        out[i] = P3{static_cast<float>(p.x() + tx), static_cast<float>(-p.y() + ty), static_cast<float>(-p.z())};
    }
}

}  // namespace lf
