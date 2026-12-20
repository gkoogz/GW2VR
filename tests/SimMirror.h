#pragma once
// Opt-in, local simulator view. Reuse the numeric diagnostic's eye reads.
// No capture from the desktop, extra DXGI swapchain, game inputs or files.
#include "EyeMetrics.h"
#include <windows.h>
#include <array>

namespace vr {
class SimMirror {
    static constexpr int w=448,h=400,band=24;
    static constexpr const wchar_t* kind=L"GW2VRLocalEyeComparison";
    struct Tile {const wchar_t* label{};std::vector<uint32_t> pixels;};
    std::array<Tile,12> tiles_{};
    HWND window_{};
    bool started_{},registered_{};
    HINSTANCE module_{};
    static LRESULT CALLBACK proc(HWND win,UINT msg,WPARAM wp,LPARAM lp) {
        if(msg==WM_NCCREATE) SetWindowLongPtrW(win,GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
        auto* self=reinterpret_cast<SimMirror*>(GetWindowLongPtrW(win,GWLP_USERDATA));
        if(msg==WM_MOUSEACTIVATE) return MA_NOACTIVATE;
        if(msg==WM_PAINT && self) {
            PAINTSTRUCT paint{};
            HDC dc=BeginPaint(win,&paint);
            self->draw(dc);
            EndPaint(win,&paint);
            return 0;
        }
        if(msg==WM_NCDESTROY && self) self->window_=nullptr;
        return DefWindowProcW(win,msg,wp,lp);
    }
    void draw(HDC dc) const {
        BITMAPINFO bitmap{};
        auto& d=bitmap.bmiHeader;
        d.biSize=sizeof(d);d.biWidth=w;d.biHeight=-h;d.biBitCount=32;d.biPlanes=1;
        d.biCompression=BI_RGB;
        SetTextColor(dc,RGB(246,230,170));
        SetBkMode(dc,TRANSPARENT);
        SelectObject(dc,GetStockObject(DEFAULT_GUI_FONT));
        for(int i=0;i<12;++i) {
            const auto& tile=tiles_[i];
            int x=i%4*w,y=i/4*(h+band);
            RECT cell{x,y,x+w,y+h+band};
            FillRect(dc,&cell,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
            if(tile.pixels.empty()) continue;
            TextOutW(dc,x+8,y+4,tile.label,lstrlenW(tile.label));
            SetDIBitsToDevice(dc,x,y+band,w,h,0,0,0,h,tile.pixels.data(),&bitmap,DIB_RGB_COLORS);
        }
    }
    void start() {
        started_=true;
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
             reinterpret_cast<LPCWSTR>(&proc),&module_)) return;
        WNDCLASSW def{};
        def.lpfnWndProc=proc;def.hInstance=module_;def.lpszClassName=kind;
        registered_=RegisterClassW(&def)!=0;
        if(!registered_) return;
        constexpr DWORD style=WS_POPUP|WS_CAPTION|WS_SYSMENU;
        constexpr DWORD extra=WS_EX_NOACTIVATE|WS_EX_TOPMOST;
        RECT rect{0,0,w*4,(h+band)*3};
        AdjustWindowRectEx(&rect,style,FALSE,extra);
        window_=CreateWindowExW(extra,kind,L"GW2 VR simulated eyes",style,24,32,
            rect.right-rect.left,rect.bottom-rect.top,nullptr,nullptr,module_,this);
        if(window_) ShowWindow(window_,SW_SHOWNOACTIVATE);
    }
public:
    ~SimMirror() {
        if(window_) DestroyWindow(window_);
        if(registered_) UnregisterClassW(kind,module_);
    }
    void poll() {
        MSG msg{};
        while(window_ && PeekMessageW(&msg,window_,0,0,PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    void pair(const EyeMetrics& m,int pose) {
        auto tile=[&](int i,int eye,const wchar_t* label) {
            const auto& f=m.eyes_[eye];
            if(f.width!=w || f.height!=h || f.rgb.size()!=w*h) return;
            auto& t=tiles_[i];t.label=label;t.pixels.resize(w*h);
            for(size_t j=0;j<f.rgb.size();++j) {
                const auto c=f.rgb[j];
                t.pixels[j]=uint32_t(c.r)<<16|uint32_t(c.g)<<8|c.b;
            }
        };
        switch(pose) {
            case 0: tile(0,0,L"Native left");tile(1,1,L"Native right");break;
            case 10: tile(2,0,L"Lit + depth fill left");tile(3,1,L"Lit + depth fill right");break;
            case 3: tile(4,0,L"Yaw 90");break;
            case 6: tile(5,0,L"Rear left");tile(6,1,L"Rear right");break;
            case 7: tile(7,0,L"Yaw 270");break;
            case 11:tile(8,0,L"Rear with 15 cm lean");break;
            case 12:tile(9,0,L"Looking up 35 degrees");break;
            case 13:tile(10,0,L"Looking down 35 degrees");break;
            case 14:tile(11,0,L"Refreshed hybrid");break;
            default:return;
        }
        if(!started_) start();
        if(window_) {InvalidateRect(window_,nullptr,FALSE);UpdateWindow(window_);}
    }
};
}
