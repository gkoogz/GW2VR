#pragma once
// Dedicated test target only. Never link this object into a player DLL.
#if !defined(GW2VR_TEST_PANEL_MAPS)
#error Panel maps need their own target
#endif
#include <d3d11.h>
#include <cstdint>

namespace vr::paneltest {
struct Header {
    uint32_t tag,version,sequence,w,h,nx,ny,flags,rects,millis;
    uint32_t sourceW,sourceH,early,late,other,overflow;
};
struct Block { unsigned char n[16]; };
struct Rect { uint16_t x[12]; };
static_assert(sizeof(Header)==64 && sizeof(Block)==16 && sizeof(Rect)==24);
inline constexpr uint64_t maxBytes=90ull*(sizeof(Header)+256*144*sizeof(Block)+4096*sizeof(Rect));
static_assert(maxBytes<64'000'000);
void start() noexcept;
void close() noexcept;
void begin(ID3D11DeviceContext*,uint64_t) noexcept;
void windows() noexcept;
void draw(ID3D11DeviceContext*) noexcept;
void offer(ID3D11Texture2D*,ID3D11ShaderResourceView*,ID3D11ShaderResourceView*,
           ID3D11ShaderResourceView*,unsigned,unsigned,unsigned) noexcept;
void present(ID3D11Texture2D*) noexcept;
}
