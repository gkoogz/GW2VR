#pragma once
#include "ShaderLink.h"
#include "PortraitView.h"
#include <array>
#include <cstdint>
#include <d3d11.h>
#include <memory>

namespace vr {
// This is a same-draw replay of the preview model. The two private buffers
// see the game's current animation, materials and depth order. Never retain
// a vertex/index buffer, game depth surface or game colour across Presents.
class PortraitStereo {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
public:
    PortraitStereo();
    ~PortraitStereo();
    using Tex=ID3D11Texture2D;
    using Code=std::shared_ptr<const std::vector<uint8_t>>;
    struct Programs { Code vs,ps; };
    struct Call {
        using Issue=void (STDMETHODCALLTYPE*)(ID3D11DeviceContext*,UINT,UINT,INT);
        using Lookup=bool (*)(ID3D11VertexShader*,ID3D11PixelShader*,Programs&);
        Issue issue{};
        Lookup lookup{};
        UINT first{};
        INT base{};
    };
    // Only accept a depth resolve belonging to this painting, before the
    // colour pass. Missing support leaves the ordinary layered screen intact.
    void surface(ID3D11DeviceContext*,const Call&,unsigned,unsigned,Tex*,ID3D11DepthStencilView*,PortraitView) noexcept;
    void nextFrame() noexcept;
    void sample(ID3D11DeviceContext*,unsigned width,unsigned height,PortraitView) noexcept;
    void resolve(ID3D11DeviceContext*,const Call&,Tex*) noexcept;
    void shade(ID3D11DeviceContext*,const Call&,Tex*) noexcept;
    bool start(ID3D11DeviceContext*,Tex* painting) noexcept;
    void draw(ID3D11DeviceContext*,const Call&,unsigned count,bool foreground) noexcept;
    bool active() const noexcept {return active_;}
    bool complete() const noexcept {return active_ && opaque_!=0;}
    Tex* eye(unsigned i) const noexcept {return i<2 && complete()?eyes_[i].image.Get():nullptr;}
    void finish() noexcept;
    void reset() noexcept;
private:
    struct Target {
        Ptr<Tex> image;
        Ptr<ID3D11RenderTargetView> color;
        Ptr<ID3D11DepthStencilView> z;
        Ptr<ID3D11ShaderResourceView> view,depth;
        Ptr<ID3D11Buffer> result,transform;
        Ptr<ID3D11UnorderedAccessView> output;
    } eyes_[2];
    struct Lighting;
    std::unique_ptr<Lighting> lighting_;
    struct LightInput {
        unsigned slot{};
        Ptr<ID3D11ShaderResourceView> original;
        ID3D11ShaderResourceView* view[2]{};
    };
    bool lightInput(ID3D11DeviceContext*,LightInput&) const noexcept;
    enum class Lens { Measure, Prior, Store };
    bool build(ID3D11DeviceContext*,PortraitView,ID3D11ShaderResourceView*,Lens,bool);
    bool matchingDepth(ID3D11ShaderResourceView*,bool& prepared) const noexcept;
    void releaseLights() noexcept;
    struct Linked {
        Ptr<ID3D11VertexShader> vs;
        Ptr<ID3D11PixelShader> ps;
        Ptr<ID3D11GeometryShader> gs;
    };
    std::vector<Linked> shaders_;
    std::size_t replace_{};
    MaterialLinkCache links_;
    Ptr<ID3D11ComputeShader> calibrate_;
    Ptr<ID3D11Buffer> observer_;
    Ptr<ID3D11UnorderedAccessView> focus_;
    Ptr<ID3D11ShaderResourceView> positions_;
    Ptr<ID3D11Device> dev_;
    unsigned w_{},h_{},opaque_{},draws_{};
    bool active_{},ready_{};
    bool init(ID3D11Device*,unsigned,unsigned);
    ID3D11GeometryShader* link(ID3D11DeviceContext*,Call::Lookup);
    bool replay(ID3D11DeviceContext*,const Call&,unsigned,bool);
};
} // namespace vr
