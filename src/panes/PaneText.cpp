#include "PaneText.h"
#include <d2d1_1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <cmath>
#include <mutex>

namespace vr::pane {
using Microsoft::WRL::ComPtr;
namespace feed {
namespace {
// Titles come from other programs. No control characters, no switches of the
// writing direction, a sensible length.
std::wstring clean(const std::wstring& from) {
    std::wstring s;
    int lines=1;
    for(const wchar_t c:from) {
        if(s.size()>=256)break;
        if(c==L'\n' && lines<3) {s+=c;++lines;continue;}
        if((c>=0x202a && c<=0x202e) || (c>=0x2066 && c<=0x2069))continue;
        s+=c<L' ' || (c>=0x7f && c<0xa0)?L' ':c;
    }
    if(!s.empty() && IS_HIGH_SURROGATE(s.back()))s.pop_back();
    return s;
}
bool rightToLeft(const std::wstring& s) noexcept {
    for(const wchar_t c:s) {               // the first letter with a direction decides
        WORD type=0;
        if(!GetStringTypeW(CT_CTYPE2,&c,1,&type))continue;
        if(type==C2_LEFTTORIGHT)return false;
        if(type==C2_RIGHTTOLEFT)return true;
    }
    return false;
}
}
bool letters(const std::wstring& raw,float pixels,float maxWidth,Bitmap& out) {
    const auto text=clean(raw);
    if(text.find_first_not_of(L" \n")==std::wstring::npos || !std::isfinite(pixels) || !std::isfinite(maxWidth))return false;
    pixels=std::clamp(pixels,8.f,128.f);
    maxWidth=std::clamp(maxWidth,2*pixels,4096.f);
    float pad=std::ceil(.25f*pixels);
    const unsigned lines=1+unsigned(std::count(text.begin(),text.end(),L'\n'));
    const float high=std::ceil(1.5f*pixels*float(lines));
    // Made anew each time. Text changes rarely, and nothing is left behind
    // when the worker ends.
    ComPtr<IDWriteFactory> write;
    ComPtr<ID2D1Factory> draw;
    ComPtr<IWICImagingFactory> images;
    ComPtr<IDWriteTextFormat> format;
    ComPtr<IDWriteInlineObject> dots;
    ComPtr<IDWriteTextLayout> layout;
    if(FAILED(DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED,__uuidof(IDWriteFactory),
                                  reinterpret_cast<IUnknown**>(write.GetAddressOf()))) ||
       FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED,draw.GetAddressOf())) ||
       FAILED(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&images))))return false;
    wchar_t locale[LOCALE_NAME_MAX_LENGTH]=L"en-us";
    GetUserDefaultLocaleName(locale,LOCALE_NAME_MAX_LENGTH);
    if(FAILED(write->CreateTextFormat(L"Segoe UI",nullptr,DWRITE_FONT_WEIGHT_SEMI_BOLD,DWRITE_FONT_STYLE_NORMAL,
                                      DWRITE_FONT_STRETCH_NORMAL,pixels,locale,&format)))return false;
    const DWRITE_TRIMMING cut{DWRITE_TRIMMING_GRANULARITY_CHARACTER,0,0};
    format->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
    format->SetReadingDirection(rightToLeft(text)?DWRITE_READING_DIRECTION_RIGHT_TO_LEFT:DWRITE_READING_DIRECTION_LEFT_TO_RIGHT);
    format->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_UNIFORM,1.5f*pixels,1.12f*pixels); // the same height in all languages
    if(lines>1)format->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
    if(SUCCEEDED(write->CreateEllipsisTrimmingSign(format.Get(),&dots)))format->SetTrimming(&cut,dots.Get());
    if(FAILED(write->CreateTextLayout(text.c_str(),UINT32(text.size()),format.Get(),maxWidth-2*pad,high,&layout)))return false;
    DWRITE_TEXT_METRICS size{};
    DWRITE_OVERHANG_METRICS over{};
    if(FAILED(layout->GetMetrics(&size)))return false;
    // One pixel more, so that rounding does not cut the last letter.
    const float wide=std::min(maxWidth-2*pad,std::ceil(size.width)+1);
    if(FAILED(layout->SetMaxWidth(wide)))return false;
    if(SUCCEEDED(layout->GetOverhangMetrics(&over)))
        pad=std::clamp(std::ceil(std::max({over.left,over.top,over.right,over.bottom})+2),pad,2*pixels);
    const UINT w=UINT(wide+2*pad),h=UINT(high+2*pad);
    ComPtr<IWICBitmap> bitmap;
    ComPtr<ID2D1RenderTarget> target;
    ComPtr<ID2D1SolidColorBrush> white;
    const auto kind=D2D1::RenderTargetProperties(D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM,D2D1_ALPHA_MODE_PREMULTIPLIED),96,96);
    if(FAILED(images->CreateBitmap(w,h,GUID_WICPixelFormat32bppPBGRA,WICBitmapCacheOnLoad,&bitmap)) ||
       FAILED(draw->CreateWicBitmapRenderTarget(bitmap.Get(),kind,&target)) ||
       FAILED(target->CreateSolidColorBrush(D2D1::ColorF(1,1,1,1),&white)))return false;
    target->BeginDraw();
    target->Clear(D2D1::ColorF(0,0,0,0));
    target->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    target->DrawTextLayout({pad,pad},layout.Get(),white.Get(),D2D1_DRAW_TEXT_OPTIONS_ENABLE_COLOR_FONT);
    if(FAILED(target->EndDraw()))return false;
    std::vector<uint32_t> drawn(size_t(w)*h);
    if(FAILED(bitmap->CopyPixels(nullptr,w*4,w*h*4,reinterpret_cast<BYTE*>(drawn.data()))))return false;
    out=finish(w,h,drawn.data());
    return !out.pixels.empty();
}
} // namespace feed

struct PaneText::State{
    static constexpr uint64_t restMs=500;
    static constexpr size_t most=64;
    struct Item{
        uint32_t key{};
        std::wstring text;
        float pixels{},maxWidth{};
        uint64_t version{},drawn{},drawnAt{},used{}; // drawn: the version in picture
        std::shared_ptr<const feed::Bitmap> picture;
        // Headset thread only.
        std::shared_ptr<const feed::Bitmap> shown;
        ComPtr<ID3D11Device> device;
        ComPtr<ID3D11ShaderResourceView> view;
    };
    std::mutex lock;
    std::vector<Item> items;
    uint64_t version{},turn{};
    bool queued{};

    static bool ready(const Item& i,uint64_t now) noexcept {
        return i.version!=i.drawn && (!i.drawnAt || now-i.drawnAt>=restMs);
    }
    // With the lock held. One text per errand, so that pictures of windows
    // come in between.
    static void queue(const std::shared_ptr<State>& state,uint64_t now) {
        if(state->queued || std::none_of(state->items.begin(),state->items.end(),[&](const Item& i) {return ready(i,now);}))return;
        feed::errand([weak=std::weak_ptr<State>(state)] {if(const auto s=weak.lock())work(s);});
        state->queued=true;
    }
    static void work(const std::shared_ptr<State>& state) {
        Item job;
        {
            std::lock_guard guard(state->lock);
            state->queued=false;
            const auto now=GetTickCount64();
            const auto i=std::find_if(state->items.begin(),state->items.end(),[&](const Item& x) {return ready(x,now);});
            if(i==state->items.end())return;
            job.key=i->key;job.text=i->text;job.pixels=i->pixels;job.maxWidth=i->maxWidth;job.version=i->version;
        }
        auto made=std::make_shared<feed::Bitmap>();
        if(!feed::letters(job.text,job.pixels,job.maxWidth,*made))made.reset(); // nothing to see
        std::lock_guard guard(state->lock);
        const auto now=GetTickCount64();
        // Cleared or thrown out meanwhile: the picture is not kept.
        for(auto& i:state->items)if(i.key==job.key && i.version>=job.version && i.drawn<job.version) {
            i.picture=std::move(made);i.drawn=job.version;i.drawnAt=now;
            break;
        }
        queue(state,now);
    }
};
void PaneText::ask(uint32_t key,const wchar_t* text,float pixels,float maxWidth) {
    if(!text)text=L"";
    if(!state_)state_=std::make_shared<State>();
    auto& s=*state_;
    std::lock_guard guard(s.lock);
    auto i=std::find_if(s.items.begin(),s.items.end(),[&](const State::Item& x) {return x.key==key;});
    if(i==s.items.end()) {
        if(s.items.size()>=State::most)
            s.items.erase(std::min_element(s.items.begin(),s.items.end(),[](const State::Item& a,const State::Item& b) {return a.used<b.used;}));
        s.items.emplace_back();
        i=s.items.end()-1;
        i->key=key;
    }
    i->used=++s.turn;
    if(!i->version || i->text!=text || i->pixels!=pixels || i->maxWidth!=maxWidth) {
        i->text=text;i->pixels=pixels;i->maxWidth=maxWidth;
        i->version=++s.version;
    }
    State::queue(state_,GetTickCount64());
}
Picture PaneText::get(ID3D11Device* device,uint32_t key) noexcept {
    if(!state_ || !device)return {};
    auto& s=*state_;
    std::lock_guard guard(s.lock);
    try {State::queue(state_,GetTickCount64());} catch(...) {} // a text that had to wait
    for(auto& i:s.items)if(i.key==key) {
        i.used=++s.turn;
        if(i.shown!=i.picture || i.device.Get()!=device) {
            ComPtr<ID3D11ShaderResourceView> view;
            if(i.picture && !feed::upload(device,*i.picture,&view))return {};
            i.view=std::move(view);i.shown=i.picture;i.device=device;
        }
        Picture p;
        if(i.view) {p.view=i.view.Get();p.width=i.shown->width;p.height=i.shown->height;}
        return p;
    }
    return {};
}
void PaneText::clear() noexcept {state_.reset();}
} // namespace vr::pane
