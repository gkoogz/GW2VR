#pragma once
#include <atomic>
#include <cstdint>
#include <d3d11.h>

struct AddonAPI_t;
namespace vr {
// Never identify a source by an address alone. The lifetime, each write
// and the device/session boundary must all agree before predicting a hit.
struct SourceRevision {
    uint64_t epoch{},resource{},write{};
    explicit operator bool() const noexcept {return epoch && resource && write;}
    bool same(const SourceRevision& rhs) const noexcept {
        return bool(*this) && epoch==rhs.epoch && resource==rhs.resource && write==rhs.write;
    }
};
#ifdef GW2VR_TEST_WRITES
namespace texture {
struct Counts {
    using Count=std::atomic<unsigned long long>;
    Count armed{},probes{},tracked{},invalidated{},lists{},foreign{},budget{},expired{};
    Count predicted{},wrong{},changed{},confirmedBytes{},unknown{},peak{};
    std::atomic<bool> requested{};
};
inline Counts counts;
bool listen(AddonAPI_t*,ID3D11DeviceContext*) noexcept;
void close(AddonAPI_t*) noexcept;
bool start(ID3D11DeviceContext*) noexcept;
void frame() noexcept;
void stop() noexcept;
SourceRevision version(ID3D11DeviceContext*,ID3D11Texture2D*,const D3D11_TEXTURE2D_DESC&,UINT stride) noexcept;
}
#endif
}
