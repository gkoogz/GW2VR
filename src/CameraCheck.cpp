#include "CameraCheck.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace vr {
namespace {
constexpr double pi = 3.141592653589793;
constexpr double deg = 180.0 / pi;
constexpr double axisTolerance = 0.001;
constexpr double ndcTolerance = 0.0015;
constexpr double distanceM = 4.0;
using V = std::array<double, 4>;

template<size_t N>
bool finite(const float (&data)[N]) {
    for (float value : data) if (!std::isfinite(value)) return false;
    return true;
}

// Good Render stores matrices in column-major order. Keep intermediate math
// in double precision as a world point and camera translation may nearly cancel.
V transform(const float* m, const V& point) {
    V result{};
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
            result[row] += m[col * 4 + row] * point[col];
    return result;
}

double dot(const V& a, const V& b) {
    return a[0]*b[0] + a[1]*b[1] + a[2]*b[2];
}

bool closeTo(const V& a, const V& b, double eps) {
    for (int i = 0; i < 4; ++i)
        if (!std::isfinite(a[i]) || std::abs(a[i] - b[i]) > eps) return false;
    return true;
}

bool matchesRay(const V& clip, double x, double y) {
    // A point at 4 m must lie in front of this LH D3D camera with clip.w
    // equal to the axial depth. The game's own depth planes may differ.
    if (std::abs(clip[3] - distanceM) > 0.002 || clip[2] <= 0 || clip[2] >= clip[3])
        return false;
    return std::abs(clip[0] / clip[3] - x) <= ndcTolerance &&
           std::abs(clip[1] / clip[3] - y) <= ndcTolerance;
}
} // namespace

std::string inspectCamera(const good_render::Camera& c) {
    if (!finite(c.position) || !finite(c.front) || !finite(c.up) || !finite(c.view) ||
        !finite(c.projection) || !finite(c.view_projection) || !std::isfinite(c.fov) ||
        !std::isfinite(c.aspect))
        return "Camera invalid (nonfinite value)";
    if (c.aspect <= 0 || c.fov <= 0 || c.fov >= pi)
        return "Camera invalid (aspect or FOV)";

    const V up{c.up[0], c.up[1], c.up[2], 0};
    const V front{c.front[0], c.front[1], c.front[2], 0};
    const V right{up[1]*front[2] - up[2]*front[1],
                  up[2]*front[0] - up[0]*front[2],
                  up[0]*front[1] - up[1]*front[0], 0};
    const bool basisOK = std::abs(dot(front,front) - 1) <= axisTolerance &&
                         std::abs(dot(up,up) - 1) <= axisTolerance &&
                         std::abs(dot(front,up)) <= axisTolerance;
    const char* basis = basisOK ? "LH basis OK" : "LH basis FAIL";
    // At camera x=0, solve y_clip/w_clip = +/-1 for the two frustum slopes.
    // The centered LH case reduces to 2*atan(1 / projection[5]).
    const auto& p = c.projection;
    if (p[0] <= 0 || p[5] <= std::abs(p[7]) || p[11] <= 0)
        return std::string(basis) + " | invalid LH perspective";
    const double fov = std::atan2(double(p[11]) - p[9], double(p[5]) - p[7]) +
                       std::atan2(double(p[11]) + p[9], double(p[5]) + p[7]);
    const bool fovOK = std::abs(fov - c.fov) * deg <= 0.1;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << basis << " | vertical FOV P/declared " << std::fixed << std::setprecision(2)
        << fov * deg << '/' << c.fov * deg << " deg " << (fovOK ? "OK" : "FAIL");
    if (!basisOK) return out.str() + " | rays skipped";

    bool viewOK = closeTo(transform(c.view, right), {1,0,0,0}, axisTolerance) &&
                  closeTo(transform(c.view, up), {0,1,0,0}, axisTolerance) &&
                  closeTo(transform(c.view, front), {0,0,1,0}, axisTolerance);
    bool separateOK = true, combinedOK = true;
    const double sy = std::tan(c.fov * .5), sx = sy * c.aspect;
    auto probe = [&](double dx, double dy) {
        V point{0,0,0,1};
        for (int i = 0; i < 3; ++i)
            point[i] = c.position[i] + distanceM * front[i] + dx * right[i] + dy * up[i];
        const V view = transform(c.view, point);
        viewOK &= closeTo(view, {dx,dy,distanceM,1}, .002);
        const V separate = transform(c.projection, view);
        const V combined = transform(c.view_projection, point);
        const double x = dx / (distanceM * sx), y = dy / (distanceM * sy);
        separateOK &= matchesRay(separate, x, y);
        combinedOK &= matchesRay(combined, x, y) && closeTo(separate, combined, .002);
    };
    // Center and a synthetic 64 mm pair at 4 m. Wider probes catch
    // incorrect scaling that a near-center test alone can miss.
    probe(0, 0);
    probe(-.032, 0);
    probe( .032, 0);
    probe(.5 * distanceM * sx, 0);
    probe(0, .5 * distanceM * sy);
    out << " | view " << (viewOK ? "OK" : "FAIL")
        << " | 4 m rays P*V " << (separateOK ? "OK" : "FAIL")
        << ", VP " << (combinedOK ? "OK" : "FAIL");
    return out.str();
}
} // namespace vr
