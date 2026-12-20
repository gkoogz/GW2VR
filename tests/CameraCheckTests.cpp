#include "CameraCheck.h"
#include <DirectXMath.h>
#include <cstdio>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace {
using namespace DirectX;
void expect(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

// Generate independently with DirectXMath's row-vector convention. As in
// good_render.h the same bytes represent column-major transforms for M*v.
good_render::Camera fixture(float fov, float aspect, float angle) {
    good_render::Camera c{};
    c.fov = XMConvertToRadians(fov);
    c.aspect = aspect;
    XMVECTOR eye = XMVectorSet(1234.5f, 345.25f, -891.75f, 1);
    const auto basis = XMMatrixRotationRollPitchYaw(angle * .25f, angle, angle * -.15f);
    XMVECTOR front = basis.r[2], up = basis.r[1];
    auto saveDirection = [](float* out, FXMVECTOR vector) {
        XMFLOAT3 temp;
        XMStoreFloat3(&temp, vector);
        std::memcpy(out, &temp, sizeof(temp));
    };
    saveDirection(c.position, eye);
    saveDirection(c.front, front);
    saveDirection(c.up, up);
    const auto view = XMMatrixLookToLH(eye, front, up);
    const auto projection = XMMatrixPerspectiveFovLH(c.fov, aspect, .1f, 10000.f);
    auto save = [](float* out, const XMMATRIX& matrix) {
        XMFLOAT4X4 temp;
        XMStoreFloat4x4(&temp, matrix);
        std::memcpy(out, &temp, sizeof(temp));
    };
    save(c.view, view);
    save(c.projection, projection);
    save(c.view_projection, XMMatrixMultiply(view, projection));
    return c;
}

void run() {
    for (auto& c : {fixture(75, 16.f/9, 0), fixture(60, 4.f/3, .35f),
                    fixture(91, 21.f/9, -1.45f), fixture(48, 1.f, 2.77f)}) {
        const auto line = vr::inspectCamera(c);
        std::puts(line.c_str());
        expect(line.find("LH basis OK") != std::string::npos &&
               line.find("P*V OK, VP OK") != std::string::npos &&
               line.find("FAIL") == std::string::npos, "valid DirectXMath camera");
        expect(line.find_first_of("\r\n") == std::string::npos && line.size() < 140, "one line");
        expect(line.find("1234") == std::string::npos && line.find("891") == std::string::npos,
               "world coordinates leaked");
    }
    const auto base = fixture(75, 16.f/9, 0);
    auto check = [](const good_render::Camera& c, const char* fragment) {
        const auto message = vr::inspectCamera(c);
        if (message.find(fragment) == std::string::npos) {
            std::fprintf(stderr, "Unexpected result: %s\n", message.c_str());
            throw std::runtime_error(fragment);
        }
    };
    check(base, "75.00/75.00 deg OK");
    auto bad = base;
    bad.up[2] += .02f;
    check(bad, "LH basis FAIL");
    bad = base;
    bad.front[2] = 2;
    check(bad, "LH basis FAIL");
    bad = base;
    bad.view[0] *= -1;
    check(bad, "view FAIL");
    bad = base;
    bad.position[0] += .25f;
    check(bad, "view FAIL");
    bad = base;
    bad.view_projection[12] += .08f;
    check(bad, "P*V OK, VP FAIL");
    bad = base;
    bad.aspect *= 1.2f;
    check(bad, "P*V FAIL");
    bad = base;
    bad.projection[8] += .025f;
    check(bad, "P*V FAIL");
    bad = base;
    bad.fov = XMConvertToRadians(80.f);
    check(bad, "75.00/80.00 deg FAIL");
    bad = base;
    bad.projection[11] = -1;
    check(bad, "invalid LH perspective");
    bad = base;
    bad.view_projection[1] = std::numeric_limits<float>::infinity();
    check(bad, "invalid");
    bad = base;
    bad.fov = std::numeric_limits<float>::quiet_NaN();
    check(bad, "invalid");
    check({}, "invalid");
}
} // namespace

int main() try {
    run();
    std::puts("PASS: camera basis, FOV, view, projection, consistency, invalid data and privacy.");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL: %s\n", e.what());
    return 1;
}
