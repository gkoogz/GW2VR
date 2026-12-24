#include "WindowCapture.h"

// Package A.
namespace vr::pane {
bool WindowCapture::start(LUID) noexcept {return false;}
void WindowCapture::stop() noexcept {}
void WindowCapture::refresh() noexcept {}
List WindowCapture::list() const noexcept {return {};}
void WindowCapture::front(HWND) noexcept {}
void WindowCapture::wish(const Wish*,unsigned) noexcept {}
void WindowCapture::renew(Id) noexcept {}
void WindowCapture::popups(const Real&,HMONITOR) noexcept {}
void WindowCapture::Reader::update(WindowCapture&,ID3D11Device*,ID3D11DeviceContext*,unsigned) noexcept {}
Picture WindowCapture::Reader::window(Id) const noexcept {return {};}
Picture WindowCapture::Reader::thumb(HWND) const noexcept {return {};}
Picture WindowCapture::Reader::icon(HWND) const noexcept {return {};}
Picture WindowCapture::Reader::popup(unsigned) const noexcept {return {};}
void WindowCapture::Reader::forget(Id) noexcept {}
} // namespace vr::pane
