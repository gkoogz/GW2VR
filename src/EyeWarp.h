#pragma once
#include "EyeResolution.h"
#ifdef GW2VR_WARP_COVER_TRIAL
#include "WarpCover.h"
#endif
#include "View.h"
#include "Observer.h"
#include <d3d11.h>
#include <wrl/client.h>

namespace vr {
// Shows a finished eye image from a newer head pose. Every pixel follows its
// own sight line through the depth of the old image, so near things move by
// the right amount and distant ones only turn. A gap that opens behind a near
// edge is filled from the farther side, never with the near thing itself.
class EyeWarp {
public:
    static constexpr unsigned tile=16;
    static constexpr EyeExtent tiles(EyeExtent size) noexcept {return {(size.width+tile-1)/tile,(size.height+tile-1)/tile};}
    // A translation shared by both older surround reads. Never applied
    // to the actual viewing rays, the native center, labels or hands.
    struct Surround {
        float shift[3]{};
        bool limited() const noexcept {return shift[0]!=0 || shift[1]!=0 || shift[2]!=0;}
        Eye sample(Eye eye) const noexcept {
            for(int k=0;k<3;++k)eye.position[k]+=shift[k];
            return eye;
        }
    };
    struct Picture {
        ID3D11ShaderResourceView* color{};   // sRGB view, linear when read
        ID3D11ShaderResourceView* depth{};   // .08 / metres, 0 is sky
        ID3D11ShaderResourceView* nearest{}; // nearest depth per tile, see summarize()
        EyeExtent size{};
        Eye eye;                             // the eye it was drawn for
        ID3D11ShaderResourceView* solid{};   // depth without water and glass, null without any
        bool orbitMotion{};                 // verified motion about the same pivot
        Surround surround{};
    };
    struct Constants {
        float across[4],up[4],back[4];       // new eye axes in the old eye, w is the new position
        float fresh[4],drawn[4];             // left, right, down, up tangents
        float size[4];                       // output, then source
        float limits[4];                     // longest path, edge fade, near metres, scale to inverse metres
        float clear[4];                      // 1 with a depth of what lies behind water and glass
    };
    static_assert(sizeof(Constants)%16==0);
    // Borrowed for exactly one display pair. These views come from the
    // same GW2 post, before the HUD, independently of the replayed eyes.
    struct Center {
        ID3D11ShaderResourceView* color{}; // ordinary SDR bytes
        ID3D11ShaderResourceView* depth{}; // linear axial metres / zFar
        CameraDelta toGame{};             // replay source -> current GW2 camera (LH)
        Lens lens{};
        float zFar{},weight{};
        explicit operator bool() const noexcept {return color && depth && weight>0;}
    };
    struct Projection {
        float right[4],up[4],forward[4];  // eye basis in game camera. w is eye position
        float lens[4];                    // slope to UV, far metres, visibility
    };
    static_assert(sizeof(Projection)==64);
    static bool project(const Eye& viewer,const Center& live,Projection& out) noexcept;
    // Called for a stereo pair before publishing the pointing rig and
    // drawing either side. Uses the same translation test as constants().
    static bool withinTravel(const Eye& fresh,const Eye& drawn,bool orbitMotion) noexcept;
    // Both eyes must be given in the same frame of reference.
    static bool constants(const Eye& fresh,unsigned w,unsigned h,const Eye& drawn,EyeExtent source,Constants& out,
                          bool orbitMotion=false) noexcept;

    struct Reached {
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target;
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        unsigned w{},h{};
        ID3D11RenderTargetView* fit(ID3D11Device* device,unsigned width,unsigned height) noexcept {
            if(w==width && h==height)return target.Get(); // null after a failure, names then show as before
            *this={};w=width;h=height;
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.Format=DXGI_FORMAT_R16_FLOAT;
            d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
            d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> image;
            if(FAILED(device->CreateTexture2D(&d,nullptr,&image)) ||
               FAILED(device->CreateShaderResourceView(image.Get(),nullptr,&view)) ||
               FAILED(device->CreateRenderTargetView(image.Get(),nullptr,&target)))target.Reset();
            return target.Get();
        }
    };
    bool init(ID3D11Device*) noexcept;
    // Once per picture, on whichever device drew it. store() also keeps the
    // depth itself. Half floats are enough for a tenth of a pixel.
    bool store(ID3D11DeviceContext*,ID3D11ShaderResourceView* depth,EyeExtent size,ID3D11RenderTargetView* copy,ID3D11RenderTargetView* nearest) noexcept;
    bool copy(ID3D11DeviceContext*,ID3D11ShaderResourceView* depth,EyeExtent size,ID3D11RenderTargetView* to) noexcept;
    bool summarize(ID3D11DeviceContext*,ID3D11ShaderResourceView* depth,EyeExtent size,ID3D11RenderTargetView* nearest) noexcept;
    // `reached` gets the depth behind every pixel for the new pose, encoded
    // like Picture::depth, negative past its edge. Whatever is drawn next can
    // stand in the picture. Water and glass are left out of it, for the game
    // shows a name through them.
    bool draw(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned w,unsigned h,const Eye& fresh,const Picture&,
              ID3D11RenderTargetView* reached=nullptr,const Center* live=nullptr) noexcept;
    // For rendering without the separate world thread the native scene
    // already occupies the target. Composite before its one HUD pass.
    bool over(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned,unsigned,const Eye&,
              ID3D11ShaderResourceView* sceneZ,ID3D11ShaderResourceView* solidZ,
              const Center&,ID3D11RenderTargetView* reached=nullptr) noexcept;
    bool usedCenter() const noexcept {return usedCenter_;}
#ifdef GW2VR_WARP_COVER_TRIAL
    WarpCover::Draw displayTrial{};
    unsigned tileAllocations{};
#endif
private:
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    void pass(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned w,unsigned h,ID3D11PixelShader*,
              ID3D11RenderTargetView* second=nullptr,ID3D11BlendState* blend=nullptr) noexcept;
    bool bindCenter(ID3D11DeviceContext*,const Eye&,const Center&,bool direct) noexcept;
    Ptr<ID3D11Device> device_;
    Ptr<ID3D11VertexShader> vs_;
    Ptr<ID3D11PixelShader> warp_,tiles_,spread_,keep_;
    Ptr<ID3D11Buffer> params_;
    Ptr<ID3D11PixelShader> hybrid_,over_;
    Ptr<ID3D11Buffer> projection_;
    Ptr<ID3D11BlendState> blend_;
    Ptr<ID3D11SamplerState> linear_;
    Ptr<ID3D11RasterizerState> raster_;
    struct Reach {
        Ptr<ID3D11RenderTargetView> target;
        Ptr<ID3D11ShaderResourceView> view;
        EyeExtent size{};
    };
    Reach reach_[2];
    unsigned recent_{};
    bool ready_{},usedCenter_{};
};
} // namespace vr
