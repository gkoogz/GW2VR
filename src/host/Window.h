#pragma once
// Sees every message of the game window before the game does. Order: our own
// callbacks, Escape and shortcuts, our menu, then the game.
#include "Abi.h"
#include <mutex>
namespace gw2vr::window {
void attach(HWND) noexcept; // from the drawing thread, once ImGui is ready
void detach() noexcept;     // puts the old procedure back if nobody followed us
HWND current() noexcept;
// Taken while ImGui reads its input at the start of a frame.
std::mutex& inputLock() noexcept;
// With the lock held, right after ImGui::NewFrame() has read the buttons.
void buttonsSeen() noexcept;
// Called on the window's own thread.
extern void (*onClose)();
extern void (*onDestroy)();

void clear() noexcept;      // drops every callback, shortcut and Escape entry

void addCallback(WNDPROC_CALLBACK);
void removeCallback(WNDPROC_CALLBACK);
void addShortcut(const char* id,INPUTBINDS_PROCESS,const char* chord);
void removeShortcut(const char* id);
void addEscape(const char* name,bool* open);
void removeEscape(const char* name);
LRESULT sendToGame(HWND,UINT,WPARAM,LPARAM);

struct Chord { UINT scan{}; bool ctrl{},alt{},shift{}; };
Chord parseChord(const char*) noexcept; // "CTRL+ALT+V". scan is 0 when it makes no sense
}
