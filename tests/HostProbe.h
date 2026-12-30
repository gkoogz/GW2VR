#pragma once
// Shared by the stand-in add-on (HostProbe.cpp), which runs inside the real
// host, and the pretend game (StandaloneTests.cpp).
#include <windows.h>
#include <atomic>
struct HostProbe {
    struct Input {float wheel,horizontal;int chars,first;bool key,left,open;};
    Input during{},after{};
    std::atomic<void(*)()> inputGate{};
    unsigned loads,unloads,render,post,saved;
    unsigned clicks{},releases{}; bool buttonHeld{};
    unsigned outOfOrder;     // PostRender without Render, wrong thread or no menu picture
    unsigned drawing;        // how often the host marked its own drawing
    unsigned messages,swallowed,shortcutDown,shortcutUp;
    DWORD thread;
    void* swap;
    bool capture;            // asks the menu to take the mouse
    bool escapeOpen;
    HWND last;
    LRESULT (*sendToGame)(HWND,UINT,WPARAM,LPARAM);
    bool slowUnload;
};
constexpr UINT probeSwallowed=WM_APP+7;
