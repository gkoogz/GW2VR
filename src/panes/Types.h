#pragma once
#include "Place.h"
#include <windows.h>
#include <algorithm>
#include <cstdint>

namespace vr::pane {
using Id=uint32_t;                         // 0 is nobody. Counts up, never used twice in a session
constexpr unsigned maxPanes=6,maxTiles=12,maxItems=maxPanes+maxTiles+1; // the last one is the panel
constexpr unsigned maxPopups=3,maxCovers=8,maxMenus=12;
constexpr Id menuIds=0xc0000000u;          // from here on: menus and dialogs of the window in use
constexpr ULONG_PTR ownInput=0x47575042;   // dwExtraInfo of all input the panes send. Not a CameraPackets tag

enum class Part:uint8_t{None,Content,Popup,Bar,Corner,Close,Tile,Panel,RoomEye};
enum class Mode:uint8_t{Off,Play,Entering,Using,Returning,Held};
enum class Refusal:uint8_t{None,Elevated,Exclusive,Hung,Covered,Gone,NoPicture,Failed,NoInput,Full,Memory,
                           Another,KeptFocus,ElevatedFront,ClickMissed};

struct Box{float u0{},v0{},u1{},v1{};      // may lie outside 0..1
           bool holds(float u,float v) const noexcept {return u>=u0 && u<u1 && v>=v0 && v<v1;}};

// Bar, X and corner of a window, in du from the middle of its lower edge.
// Right and down are positive. Drawing and hit() read the same numbers.
struct Controls{
    static constexpr float down=1.7f;                          // middle of the bar and of the X
    static constexpr float barHeight=.6f,close=1.05f,corner=1.6f;   // as drawn. The last two are radii
    static constexpr float barMore=1.f,barReach=1.3f,closeReach=1.4f,cornerReach=1.7f; // where a click counts
    static float barWidth(float width) noexcept {return std::min(14.f,.45f*width);}
    static float closeAt(float width) noexcept {return -.5f*barWidth(width)-2.6f;}
};

struct Item{                               // one window, tile or the panel, as drawn
    Id id{};                               // tiles: index+1 in the list on display
    Pane place{};
    Box popups[maxPopups]{};
    uint8_t popupCount{};
    Part whole=Part::Content;              // Content, Tile or Panel. Only Content has controls
    bool inert{};                          // drawn, but a click goes to what is behind it
};

// Written once per headset refresh by the headset thread.
struct Scene{
    uint64_t time{};                       // GetTickCount64
    Pane sheet{};                          // the game's rectangle. Everything inside is "gold"
    Item items[maxItems]{};                // front to back, as drawn. Panel and tiles come first
    uint8_t count{};
    Box menus[maxMenus]{};                 // add-on windows in 0..1 of the sheet, behind all windows
    uint8_t menuCount{};
    bool pointer{};                        // the pointer may leave the rectangle now
    bool panel{},pinned{};
    // The free pointer, and the travel of that hand which it already contains.
    uint32_t handSerial{};
    float ringYaw{},ringPitch{};
    double ringX{},ringY{};
    bool ringSeen{};                       // inside the lenses, so a click may act
    // Where the ordinary gold ring was really shown, for which hand pixel.
    struct Gold{
        bool valid{};float u{},v{};Sight sight{};
        View lens{}; // absolute client pixels use this pair's clipping, if any
    } gold;
    // The used window: is it in view, where the rim is nearest to it, and
    // which picture of it is on display.
    struct User{Id id{};bool seen{};float rimYaw{},rimPitch{};int64_t picture{};unsigned width{},height{};} user;
    Pane eye{};                            // local theater control, behind all floating windows
};

struct Hit{Id id{};Part part{};
           bool menu{};                    // an add-on window, nothing of ours in front. No part, the click is the game's
           float u{},v{},range{};
           explicit operator bool() const noexcept {return part!=Part::None;}};
Hit hit(const Scene&,const Sight&,bool freeRay=true) noexcept;             // in-game gold never activates the eye
bool onSheet(const Scene&,const Sight&,float& u,float& v) noexcept;        // inside the game's rectangle
void showGold(Scene&,const View&,float u,float v,bool limit) noexcept;
Sight goldSight(const Scene&,float u,float v,bool absolute=false) noexcept; // the hand's pixel as the player sees it
bool underGold(const Scene&) noexcept;                                     // something of ours lies under the gold ring as shown

enum class Zone:uint8_t{Game,Free};
struct Hand{                               // one writer: the game window thread or the input thread
    uint32_t serial{};                     // new at every change into Free
    Zone zone{};
    float startYaw{},startPitch{};         // direction from the seat at that change
    double x{},y{};                        // travel since then in pixels, right and down positive
    Id held{};Part part{};float u{},v{};   // the press we own, where it began
    bool onContent{};                      // use mode: the real cursor is on the used window, at u and v
    uint64_t time{};
};
Sight pointerAt(const Scene&,const Hand&) noexcept;                        // ring plus the rest of the travel

struct Event{
    enum class Kind:uint8_t{None,Press,Release,Cancel,Wheel,Home,          // mouse
                            Open,Step,Choose,Close,Tap} kind{};            // panel
    Hit hit{};
    float yaw{},pitch{};
    int amount{};                          // Wheel: 120 per notch. Step: +1 right, -1 left
    bool pinned{};                         // Open
    Refusal why{};                         // Cancel: this press was swallowed, for this reason. None: a drag ended
    uint64_t time{};
};

struct Focus{Mode mode{};Id user{};Refusal why{};uint32_t serial{};
             uint64_t since{};             // GetTickCount64
             int64_t entered{};};          // QueryPerformanceCounter in 100 ns, like the capture's frame times

struct Real{                               // the used window on the desktop, physical pixels
    Id id{};
    uint64_t time{};
    bool front{};                          // it or its own pop-up is the front window
    RECT bounds{};                         // DWMWA_EXTENDED_FRAME_BOUNDS
    RECT popups[maxPopups]{};uint8_t popupCount{};           // its menus and dialogs, the front one last
    struct Menu{Id id{};HWND window{};DWORD pid{},tid{};} menus[maxPopups]{}; // the same ones
    RECT covers[maxCovers]{};uint8_t coverCount{};
};

struct Menus {
    Box boxes[maxMenus]{};uint8_t count{};uint64_t time{};
    bool holds(float u,float v) const noexcept {
        for(unsigned i=0;i<count && i<maxMenus;++i)if(boxes[i].holds(u,v))return true;
        return false;
    }
};

struct Request{enum class Kind:uint8_t{None,Restore,Forget,Use,Home,Cancel} kind{};
               Id id{};HWND window{};DWORD pid{},tid{};float u{.5f},v{.5f};};
struct Answer{Request::Kind kind{};Id id{};Refusal why{};};
} // namespace vr::pane
