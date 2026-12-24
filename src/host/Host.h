#pragma once
// GW2VR's own host: the parts of the process it owns, from the first swap
// chain to the end of the game window. See docs/Standalone.md for the order.
#include "Abi.h"
#include "Entry.h"
struct IDXGISwapChain;
extern "C" AddonDefinition_t* GetAddonDef(); // the add-on in this same DLL
namespace gw2vr::host {
int start(const HostStart&) noexcept;
// Everything below runs on the thread that presents the game's picture.
void beforePresent(IDXGISwapChain*,UINT flags) noexcept;
void afterPresent(IDXGISwapChain*,HRESULT) noexcept;
bool hookPresent(IDXGISwapChain*) noexcept; // Present.cpp
}
