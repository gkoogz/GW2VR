#pragma once
#include "Settings.h"
#include <array>
#include <atomic>
#include <cstdint>
#include <string>
#include <windows.h>

namespace vr {
// Our own shortcuts. message() runs on the thread of the game window and
// sees every key before the game. Everything else runs on the render thread.
// Both sides meet only in atomics.
class Hotkeys {
public:
    static constexpr size_t count=size_t(KeyAction::Count);
    static constexpr unsigned bit(KeyAction a) {return 1u<<unsigned(a);}
    static const char* title(KeyAction);
    static const char* hint(KeyAction);
    static std::string name(const KeyChord&); // "Ctrl+Alt+V", follows the keyboard layout
    // Why a key cannot be used, or null. arrows: the mod itself sends the
    // two arrow keys to turn the character.
    static const char* refused(const KeyChord&,bool arrows);

    // Without windows that key stays with the game.
    void bind(const std::array<KeyChord,count>&,bool arrows,bool windows=false) noexcept;
    void typing(bool on) noexcept {typing_=on;}
    // True when the game must not see the message.
    bool message(UINT,WPARAM,LPARAM) noexcept;
    // altGr: the key that makes a letter reports itself as Ctrl and Alt.
    bool message(UINT,WPARAM,LPARAM,uint8_t mods,bool altGr=false) noexcept;
    unsigned take(unsigned mask=~0u) noexcept {return pressed_.load() & mask ? pressed_.fetch_and(~mask) & mask : 0;}
    void reset() noexcept;

    // Rebinding. The next key that is not a modifier becomes the answer.
    void listen() noexcept {offer_=0;listening_=true;}
    void ignore() noexcept {listening_=false;offer_=0;}
    bool listening() const noexcept {return listening_;}
    bool answer(KeyChord&) noexcept; // false while waiting. Empty after Esc.
private:
    static constexpr uint32_t some=1u<<24;
    static constexpr uint32_t pack(const KeyChord& k) {return uint32_t(k.code)|uint32_t(k.mods)<<16;}
    std::array<std::atomic<uint32_t>,count> bound_{};
    std::atomic<uint32_t> offer_{};
    std::atomic<unsigned> pressed_{};
    std::atomic<bool> typing_{},arrows_{},listening_{};
    std::array<uint16_t,8> held_{}; // window thread only
    bool hold(uint16_t code) noexcept;
};
} // namespace vr
