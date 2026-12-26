#pragma once
#include "Bridge.h"
#include "View.h"
#include "HudPlacement.h"

namespace vr {
class Project {
public:
    void init(ID3D11Device*);
    void draw(ID3D11DeviceContext*, ID3D11RenderTargetView*, unsigned w, unsigned h,
              const Eye&, const Sample&, bool hud, bool cursor, bool overHistory=false,
              Lens aperture={},float scale=1,const float* headCenter=nullptr,
              const HudPlacement* panel=nullptr,bool cursorOnly=false);
private:
    ComPtr<ID3D11VertexShader> vs_,theaterVs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11Buffer> params_,sheet_;
    ComPtr<ID3D11SamplerState> linear_, point_;
    ComPtr<ID3D11BlendState> composite_;
};
}
