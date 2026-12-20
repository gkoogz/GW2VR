#pragma once
#include "Observer.h"
#include "good_render.h"
#include <DirectXMath.h>
#include <cmath>

namespace vr {

// One instance per XR session, shared between eyes on the render worker.
// Capture the camera axes at recenter, then express each fresh XR pose in
// the current source view. The observer follows the game's camera position.
// This changes the view direction only within the available source geometry.
class Heading {
    good_render::Camera initial_{}; // only front and up populated
    bool anchored_ = false;

    static bool validEye(const Eye& eye) noexcept {
        double norm = 0;
        for (float q : eye.orientation) norm += double(q)*q;
        for (float p : eye.position) if (!std::isfinite(p)) return false;
        return std::abs(norm - 1) <= .001 && eye.left < eye.right && eye.down < eye.up &&
            std::isfinite(eye.left) && std::isfinite(eye.right) &&
            std::isfinite(eye.down) && std::isfinite(eye.up);
    }

    static bool horizontal(const good_render::Camera& current, float x, float z, Eye& localEye) noexcept {
        Heading horizon;
        horizon.initial_.front[0] = x;
        horizon.initial_.front[2] = z;
        horizon.initial_.up[1] = 1;
        horizon.anchored_ = true;
        return horizon.align(current, localEye);
    }

public:
    // Follow the current camera's azimuth, but start head motion from a
    // level horizon. At the poles the camera has no reliable azimuth.
    static bool level(const good_render::Camera& current, Eye& localEye) noexcept {
        const float x = current.front[0], z = current.front[2];
        const float length = std::hypot(x, z);
        if (!std::isfinite(length) || length <= 1e-5f) return false;
        return horizontal(current, x / length, z / length, localEye);
    }

    // headingYaw is the desk's absolute world heading in radians, positive
    // left. The source may be looking elsewhere, e.g. during a free look.
    // Both eyes use the same heading and retain their own XR pose and lens.
    static bool desk(const good_render::Camera& current, float headingYaw, Eye& localEye) noexcept {
        if (!std::isfinite(headingYaw)) return false;
        return horizontal(current, -std::sin(headingYaw), std::cos(headingYaw), localEye);
    }

    void reset() noexcept {
        initial_ = {};
        anchored_ = false;
    }

    // localEye is relative to the recentered headset, never the previous
    // output. On failure leave it unchanged and discard the old anchor.
    bool align(const good_render::Camera& current, Eye& localEye) noexcept {
        using namespace DirectX;
        CameraDelta change;
        if (!validEye(localEye) ||
            !relativeCamera(anchored_ ? initial_ : current, current, change)) {
            reset();
            return false;
        }
        if (!anchored_) {
            for (int i = 0; i < 3; ++i) {
                initial_.front[i] = current.front[i];
                initial_.up[i] = current.up[i];
            }
            anchored_ = true;
            return true;
        }

        // Conjugate the LH view rotation by diag(1,1,-1) to obtain the
        // RH XR rotation. Ignore camera translation, including for IPD.
        const auto* m = change.rotation;
        const auto basis = XMMatrixSet(
             m[0],  m[1], -m[2], 0,
             m[3],  m[4], -m[5], 0,
            -m[6], -m[7],  m[8], 0,
                0,     0,     0, 1);
        const auto adjustment = XMQuaternionNormalize(XMQuaternionRotationMatrix(basis));
        const auto* q = localEye.orientation;
        const auto* p = localEye.position;
        // DirectXMath composes the first argument followed by the second.
        const auto combined = XMQuaternionMultiply(XMVectorSet(q[0], q[1], q[2], q[3]), adjustment);
        XMFLOAT4 orientation;
        XMFLOAT3 position;
        XMStoreFloat4(&orientation, XMQuaternionNormalize(combined));
        XMStoreFloat3(&position, XMVector3Rotate(XMVectorSet(p[0], p[1], p[2], 0), adjustment));

        const Eye result{{orientation.x, orientation.y, orientation.z, orientation.w},
                         {position.x, position.y, position.z},
                         localEye.left, localEye.right, localEye.down, localEye.up};
        if (!validEye(result)) {
            reset();
            return false;
        }
        localEye = result;
        return true;
    }
};
} // namespace vr
