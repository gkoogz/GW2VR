#pragma once
#include "Bridge.h"

namespace vr {
class Scene;
// One reusable 16:9 source render, with the same lens and depth contract the
// game projection consumes. This is synthetic geometry, independent of GW2.
class ReferenceFrame {
public:
    void init(ID3D11Device*, ID3D11DeviceContext*);
    // Radians. Positive heading looks right, positive pitch looks up.
    void capture(ID3D11DeviceContext*, Scene&, float heading, float pitch = 0.f);
    const Sample& sample() const { return sample_; }
    bool submit(ID3D11DeviceContext*, Bridge&);
private:
    Sample sample_;
    ComPtr<ID3D11Texture2D> color_;
    ComPtr<ID3D11RenderTargetView> world_, depth_;
};
}
