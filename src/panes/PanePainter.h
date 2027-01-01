#pragma once
#include "Types.h"
#include <d3d11.h>
#include <wrl/client.h>

// Rounded rectangles on a curved pane. One shader.
namespace vr::pane {
// Colours are display values as in the menu. Alpha is what really covers.
// Drawing blends in linear light, where a little of a bright sky goes a long
// way: veil() turns "looks 92 % opaque" into the alpha for it.
inline float veil(float look) noexcept {return 1-std::pow(1-std::clamp(look,0.f,1.f),2.2f);}

enum class Shape:uint8_t{Box,Cross,Corner,Ring,Eye,EyeOff}; // Corner: the lower right quarter of a circle
struct Quad{const Pane* pane{};float x{},y{},halfWidth{},halfHeight{}; // du from the middle of the pane, right and up positive
            float radius{},line{};float colour[4]{1,1,1,1};  // line: only an outline of this width, inside the edge
            // An image fills the box. With mask it has its own transparency
            // (text, icons), otherwise it is taken as opaque.
            ID3D11ShaderResourceView* image{};float uv[4]{0,0,1,1};
            bool mask{};
            // A glow that ends this far outside the box. Its alpha is how
            // strong it looks, veil() is included. With a mask it is the
            // blurred shape of the letters in one colour, with ordinary alpha.
            float soft{};
            Shape shape{};};                                 // Ring: radius is half the height of its two gaps
class PanePainter{
public:
    bool init(ID3D11Device*) noexcept;
    void begin(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned w,unsigned h,const Eye&,float worldScale) noexcept;
    void draw(const Quad&) noexcept;
    void eyeButton(const Pane&,bool open,bool hover,bool pressed) noexcept;
    // Stands in for the gold pointer while its program is not ready.
    void ring(const Sight&,float range,float red,float opacity) noexcept;
    void end() noexcept;
private:
    struct Constants;
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11VertexShader> vs_;
    Ptr<ID3D11PixelShader> ps_;
    Ptr<ID3D11Buffer> constants_;
    Ptr<ID3D11SamplerState> sampler_;
    Ptr<ID3D11BlendState> blend_;
    Ptr<ID3D11DepthStencilState> depth_;
    Ptr<ID3D11RasterizerState> raster_;
    bool ready_{};
    ID3D11DeviceContext* ctx_{};                             // between begin() and end()
    Eye eye_{};
    float scale_{},pixel_{};                                 // pixel_: du of one eye pixel in the middle
};
} // namespace vr::pane
