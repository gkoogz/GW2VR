#pragma once
// Optional study only. The incoming draws belong to another context.
// Never touch its ImGui state, invoke its callbacks, or run its shaders.
#include <d3d11.h>
#include <wrl/client.h>
#include <array>
#include <cstdint>

namespace vr {
class AddonWindows {
    template<class T> using Ref=Microsoft::WRL::ComPtr<T>;
public:
    struct Counts {
        unsigned frames{},indexed{},packed{},output{},blend{},raster{},matrix{},matched{},sampled{},packets{},copiedKiB{};
        unsigned saved{},missing{},aborted{},overflow{},sent{},busy{},closed{},maxWidth{},maxHeight{};
    } counts;
    static constexpr unsigned packetLimit=8,commandLimit=512,byteLimit=16*1024*1024;
    AddonWindows()=default;
    ~AddonWindows(){discard();}
    AddonWindows(const AddonWindows&)=delete;
    AddonWindows& operator=(const AddonWindows&)=delete;

    // Admits one immediate context and one presentation surface only.
    // The identity of the swap-chain image is borrowed, never retained.
    void begin(ID3D11DeviceContext*,ID3D11Texture2D*,bool deferred,bool sample) noexcept;
    static void observe(ID3D11DeviceContext* c,UINT n,UINT first,INT base) noexcept {
        auto* self=active_;
        if(self && self->context_==c)self->take(c,n,first,base);
    }
    void seal() noexcept;
    void discard() noexcept;
    // A missing pre-host checkpoint must not publish an incomplete pass.
    void requireSealed() noexcept {if(context_) {++counts.aborted;discard();}}
    ID3D11Texture2D* nativeImage(ID3D11Texture2D*) const noexcept;
    bool valid(ID3D11Device*,unsigned w,unsigned h) const noexcept;
    bool present() const noexcept {return sealed_ && accepted_ && !overflow_;}
    bool sampled() const noexcept {return present() && commands_>0;}
    void expand(float bounds[4]) const noexcept;
    // Caller binds its own exact-alpha menu pipeline and saves D3D state.
    void draw(ID3D11DeviceContext*) const noexcept;
private:
    struct Packet {
        Ref<ID3D11Buffer> v,i,projection;
        UINT vb{},ib{};
    };
    struct Command {
        Ref<ID3D11ShaderResourceView> image;
        Ref<ID3D11SamplerState> sampler;
        D3D11_RECT clip{};
        UINT n{},first{},packet{},offset{},indexOffset{};
        INT base{};
        DXGI_FORMAT format{};
    };
    inline static thread_local AddonWindows* active_{};
    Ref<ID3D11Device> device_;
    ID3D11DeviceContext* context_{};
    uintptr_t surface_{};
    D3D11_TEXTURE2D_DESC desc_{};
    Ref<ID3D11Texture2D> before_;
    Ref<ID3D11Buffer> sourceV_,sourceI_,sourceCB_;
    std::array<Packet,packetLimit> packet_{};
    std::array<Command,commandLimit> command_{};
    UINT packets_{},commands_{},endIndex_{},bytes_{};
    bool deferred_{},sample_{},sealed_{},accepted_{},protected_{},overflow_{};

    void take(ID3D11DeviceContext*,UINT,UINT,INT) noexcept;
    bool saveNative(ID3D11Texture2D*) noexcept;
    bool copy(ID3D11Buffer*,ID3D11Buffer*,ID3D11Buffer*,UINT vb,UINT ib) noexcept;
};
} // namespace vr
