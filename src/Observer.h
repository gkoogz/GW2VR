#pragma once
#include "View.h"

namespace good_render { struct Camera; }

namespace vr {

// Centered perspective source. For a point at positive axial depth d,
// clip = (x / tanX, y / tanY, zScale * d + zBias, d). Depth, near and
// far are in the source renderer's units, not necessarily metres.
// Use the actual projection's depth coefficients. Good Render's published
// overlay projection and its linear depth range do not specify game clip Z.
struct ClipSource {
    Lens lens{};
    float unitsPerMeter = 0;
    float zScale = 0;
    float zBias = 0;

    static ClipSource perspective(Lens lens, float unitsPerMeter,
                                  float nearZ, float farZ, bool reverseZ = false) noexcept;
    bool valid() const noexcept;
};

// The game measures in inches. A fitted scale (units per metre) this close
// to one is one. Anything else, like metres, stays as it was measured.
constexpr float wholeInch(float units) noexcept {
    constexpr float inch=39.3700787f;
    return units>=.9925f*inch && units<=1.0075f*inch ? inch : units;
}

// Rigid change of LH view coordinates, row-major. For points in metres,
// p_to = mul(p_from, rotation) + translation. For directions omit translation.
struct CameraDelta {
    float rotation[9]{};
    float translation[3]{};
};
bool relativeCamera(const good_render::Camera& from, const good_render::Camera& to,
                    CameraDelta& out) noexcept;

// HLSL: row_major float4x4 M; SV_Position = mul(sourceClip, M).
// Apply at geometry stage, before clipping and division by w. Optional delta
// brings a previous source view into the current observer frame. Eye poses
// use XR conventions relative to that observer. A turn about the observer
// changes orientation alone. Only geometry submitted by the source exists.
// On invalid input returns false and clears the output. Skip the draw.
bool eyeClipMatrix(const ClipSource& source, const Eye& eye, float out[16],
                   const CameraDelta* delta = nullptr) noexcept;

// Multiply float4(sourceClip.xy,H,sourceClip.w) by this matrix for
// eye clip space with reversed depth 0.08 / metres. Use H=1 for
// finite points and H=0 for directions. Keep eyeClipMatrix for
// callers working directly with the original source clip convention.
bool eyePointMatrix(const ClipSource& source,const Eye& eye,float out[16],
                    const CameraDelta* delta=nullptr) noexcept;

// Plane in the game's left-handed camera space. The signed height of
// a point in metres is dot(up,point) + height. Only the primary
// capture's meshes belong in the guide to its reflection attachment.
struct ReflectionPlane {
    float up[3]{};
    float height{}, scale{};
    Lens lens{};
    static ReflectionPlane water(const good_render::Camera& camera, Lens lens) noexcept;
    bool valid() const noexcept;
};

// The mirrored attachment has its vertical axis reversed. An oblique
// near plane clips the lake bed. For a visible surface the stored D32
// value is 1 - scale * (height above water / mirrored axial distance).
bool reflectionClipMatrix(const ClipSource& source, const ReflectionPlane& plane,
                          float out[16]) noexcept;

} // namespace vr
