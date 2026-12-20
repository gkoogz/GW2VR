#include "Survey.h"
#include "CameraCheck.h"
#include "good_render.h"
#include <d3d11_1.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace vr {
namespace {
using Microsoft::WRL::ComPtr;
constexpr unsigned timeoutPosts = 120;
constexpr unsigned maxRows = 12;

const char* momentName(unsigned id) {
    switch (id) {
    case good_render::MOMENT_AFTER_OPAQUE: return "After opaque";
    case good_render::MOMENT_AFTER_DECALS: return "After decals";
    case good_render::MOMENT_SURFACE_END: return "Surface end";
    case good_render::MOMENT_WORLD_FINISHED: return "World finished";
    case good_render::MOMENT_BEFORE_WINDOWS: return "Before windows";
    case good_render::MOMENT_UI_FINISHED: return "UI finished";
    default: return "Unknown moment";
    }
}

std::string formatName(DXGI_FORMAT f) {
    switch (f) {
    case DXGI_FORMAT_R8G8B8A8_UNORM: return "RGBA8";
    case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return "RGBA8_sRGB";
    case DXGI_FORMAT_B8G8R8A8_UNORM: return "BGRA8";
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB: return "BGRA8_sRGB";
    case DXGI_FORMAT_R10G10B10A2_UNORM: return "RGB10A2";
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return "RGBA16F";
    case DXGI_FORMAT_R32_FLOAT: return "R32F";
    case DXGI_FORMAT_R16_FLOAT: return "R16F";
    default: return "DXGI(" + std::to_string(static_cast<unsigned>(f)) + ")";
    }
}

void texture(std::ostream& out, ID3D11View* view, DXGI_FORMAT format, UINT mip) {
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> tex;
    view->GetResource(&resource);
    if (!resource || FAILED(resource.As(&tex))) {
        out << "non-2D " << formatName(format);
        return;
    }
    D3D11_TEXTURE2D_DESC desc{};
    tex->GetDesc(&desc);
    // Show what this view sees, including a nonzero mip or a typed view of a typeless allocation.
    mip = std::min(mip, 31u);
    out << std::max(1u, desc.Width >> mip) << 'x' << std::max(1u, desc.Height >> mip)
        << ' ' << formatName(format);
    if (desc.SampleDesc.Count > 1) out << " MSAAx" << desc.SampleDesc.Count;
}

void depth(std::ostream& out, ID3D11ShaderResourceView* srv) {
    if (!srv) { out << '-'; return; }
    D3D11_SHADER_RESOURCE_VIEW_DESC desc{};
    srv->GetDesc(&desc);
    UINT mip = 0;
    if (desc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2D) mip = desc.Texture2D.MostDetailedMip;
    if (desc.ViewDimension == D3D11_SRV_DIMENSION_TEXTURE2DARRAY) mip = desc.Texture2DArray.MostDetailedMip;
    texture(out, srv, desc.Format, mip);
}

void target(std::ostream& out, ID3D11DeviceContext* ctx) {
    ComPtr<ID3D11RenderTargetView> rtv;
    ctx->OMGetRenderTargets(1, &rtv, nullptr);
    if (!rtv) { out << '-'; return; }
    D3D11_RENDER_TARGET_VIEW_DESC desc{};
    rtv->GetDesc(&desc);
    UINT mip = 0;
    if (desc.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2D) mip = desc.Texture2D.MipSlice;
    if (desc.ViewDimension == D3D11_RTV_DIMENSION_TEXTURE2DARRAY) mip = desc.Texture2DArray.MipSlice;
    texture(out, rtv.Get(), desc.Format, mip);
}

void constants(std::ostream& out, ID3D11DeviceContext* ctx) {
    ComPtr<ID3D11DeviceContext1> newer;
    ctx->QueryInterface(IID_PPV_ARGS(&newer));
    auto describe = [&](bool vertex, UINT slot) {
        ComPtr<ID3D11Buffer> buffer;
        UINT first = 0, count = 0;
        if (newer) {
            if (vertex) newer->VSGetConstantBuffers1(slot, 1, &buffer, &first, &count);
            else newer->PSGetConstantBuffers1(slot, 1, &buffer, &first, &count);
        } else {
            if (vertex) ctx->VSGetConstantBuffers(slot, 1, &buffer);
            else ctx->PSGetConstantBuffers(slot, 1, &buffer);
        }
        if (!buffer) { out << '-'; return; }
        D3D11_BUFFER_DESC d{};
        buffer->GetDesc(&d);
        out << d.ByteWidth;
        // D3D11.1 reports offsets and lengths in 16-byte constants.
        if (count && (first || count * 16u < d.ByteWidth))
            out << '[' << first * 16u << '+' << count * 16u << ']';
    };
    out << "  VS b0..3=";
    for (UINT i = 0; i < 4; ++i) {
        if (i) out << ',';
        describe(true, i);
    }
    out << "  PS b0=";
    describe(false, 0);
}
} // namespace

void Survey::arm() {
    posts_ = seen_ = 0;
    camera_ = false;
    report_ = "GW2 VR | Good Render API v" + std::to_string(good_render::MOMENT_VERSION) +
              " | callback order, buffer sizes in bytes\n";
    armed_ = true;
}

void Survey::observe(const good_render::Moment& m) {
    if (!armed_ || seen_ >= maxRows) return;
    std::ostringstream out;
    out.imbue(std::locale::classic());
    if (!camera_ && m.camera && std::isfinite(m.camera->fov) && m.camera->fov > 0.f &&
        m.camera->fov < 3.14159265f && std::isfinite(m.camera->aspect) && m.camera->aspect > 0.f) {
        const double vfov = m.camera->fov;
        const double hfov = 2.0 * std::atan(std::tan(vfov * .5) * m.camera->aspect);
        constexpr double degrees = 180.0 / 3.141592653589793;
        out << std::fixed << std::setprecision(2) << "Camera FOV " << vfov * degrees << " deg V, "
            << hfov * degrees << " deg H | aspect " << std::setprecision(4) << m.camera->aspect << '\n';
        out << inspectCamera(*m.camera) << '\n';
        camera_ = true;
    }
    out << ++seen_ << ". " << momentName(m.moment);
    if (m.map) out << " (map)";
    out << "  RT0=";
    const bool immediate = m.context && m.context->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE;
    if (immediate) target(out, m.context);
    else out << "context unavailable";
    out << "  Z=";
    depth(out, m.linear_depth);
    if (std::isfinite(m.z_far) && m.z_far > 0.f)
        out << "  far=" << std::fixed << std::setprecision(1) << m.z_far << " m";
    out << '\n';
    if (immediate) {
        constants(out, m.context);
        out << '\n';
    }
    report_ += out.str();
}

void Survey::finish(IDXGISwapChain* swap) {
    if (!armed_) return;
    if (!seen_ && ++posts_ < timeoutPosts) return;
    armed_ = false;
    if (!seen_) report_ += "No Good Render callbacks in 120 posts. Check the add-on and close the map.\n";
    if (!camera_) report_ += "Camera unavailable\n";
    if (seen_ == maxRows) report_ += "Callback limit reached\n";
    DXGI_SWAP_CHAIN_DESC d{};
    if (!swap || FAILED(swap->GetDesc(&d))) {
        report_ += "Swapchain unavailable";
        return;
    }
    report_ += "Swapchain " + std::to_string(d.BufferDesc.Width) + "x" + std::to_string(d.BufferDesc.Height)
        + " " + formatName(d.BufferDesc.Format) + " | buffers " + std::to_string(d.BufferCount)
        + " | samples " + std::to_string(d.SampleDesc.Count) + (d.Windowed ? " | windowed" : " | fullscreen");
}
} // namespace vr
