#pragma once
#include "WindowList.h"
#include <atomic>
#include <d3d11.h>
#include <algorithm>
#include <functional>
#include <thread>

// Live pictures of windows. The worker has its own device. WinRT headers
// stay in the .cpp.
namespace vr::pane {
// Everything that is wanted now, once per headset refresh. Whatever is
// missing in the next call ends. thumb: a small picture for a tile. It is
// taken once, and goes on as long as perSecond is above 0. Small pictures
// start in the order of rank, then of the list. If a tile becomes a window,
// its capture goes on without a break.
struct Wish{Id id{};HWND window{};DWORD pid{},tid{};uint8_t perSecond{};uint8_t rank{};bool thumb{};}; // rank 0: used
// Colours are B8G8R8A8 in sRGB, read as linear light. Windows are opaque,
// their alpha means nothing. Icons and text are premultiplied in linear light.
// width and height are what the program shows, also if the picture is smaller.
struct Picture{ID3D11ShaderResourceView* view{};float uv[4]{0,0,1,1};unsigned width{},height{};
               int64_t time{};bool stale{};Refusal why{};bool browser{};};  // time: SystemRelativeTime. stale: nothing newer is coming now

// The inner parts. Only tests use them directly.
namespace feed {
struct Frame{ID3D11Texture2D* image{};unsigned width{},height{};int64_t time{};  // the content may be larger or smaller than the image
             unsigned x{},y{};};           // where it begins, for a piece of the monitor
class Session{                             // one window being captured
public:
    virtual ~Session()=default;
    virtual bool newest(Frame&) noexcept=0;            // empties the queue of Windows. The frame is valid until release()
    virtual void release() noexcept=0;
    virtual bool resize(unsigned width,unsigned height) noexcept=0; // the next frame may still be an old one, see its time
};
struct Bitmap{unsigned width{},height{};std::vector<uint32_t> pixels;}; // with all its smaller copies behind it
struct State{bool alive{},iconic{},guarded{};unsigned width{},height{};bool browser{};};
// What the worker asks of Windows. Tests bring their own.
class Desktop{
public:
    virtual ~Desktop()=default;
    virtual double now() noexcept;                     // ms, on the clock of Frame::time
    virtual uint64_t memory() noexcept {return 400ull<<20;}  // graphics memory for all windows
    virtual bool begin(ID3D11Device*) noexcept=0;      // worker thread. False: this Windows cannot do it
    virtual void end() noexcept=0;
    virtual std::vector<HWND> windows()=0;             // top first
    virtual bool entry(HWND,Entry&)=0;                 // false: does not belong in the list
    virtual Bitmap icon(HWND)=0;
    virtual State state(HWND,DWORD pid,DWORD tid) noexcept=0;
    virtual std::unique_ptr<Session> open(HWND,bool& refused) noexcept=0; // refused: this window only, not a fault
    // A menu or a dialog of the window in use, cut out of the monitor's picture.
    virtual std::unique_ptr<Session> piece(HWND w,bool& refused) noexcept {return open(w,refused);}
};
std::shared_ptr<Desktop> windowsDesktop();

// When the next picture of a window is due. Milliseconds.
class Pace{
public:
    static constexpr double old=40;
    bool due(double now,unsigned perSecond) const noexcept {return perSecond && now>=at(perSecond);}
    double at(unsigned perSecond) const noexcept {return again_?0:due_-250./std::max(1u,perSecond);} // a quarter early, frames jitter
    // age: how long ago Windows drew what was sent. After a pause the queue
    // holds old frames, so the next one follows at once.
    void sent(double now,double age,unsigned perSecond) noexcept {
        const double period=1000./std::max(1u,perSecond);
        again_=age>old;
        if(!again_)due_=std::max(due_+period,now+.5*period);
    }
    void wait(double until) noexcept {due_=std::max(due_,until);again_=false;}
    void restart() noexcept {due_=0;again_=false;}
private:
    double due_{};
    bool again_{};
};
// How many finished pictures the headset takes per refresh.
class Budget{
public:
    static constexpr double perRefresh=5e6,most=8e6;   // pixels
    struct Offer{unsigned pixels{};uint8_t rank{};uint64_t served{};}; // pixels 0: nothing new
    void refresh(unsigned ease) noexcept {saved_=std::min(most,saved_+(ease?.5:1.)*perRefresh);}
    // The next one to take, or -1. Lower rank first, then whoever waits
    // longest. Nobody overtakes one that is too large for this refresh.
    int next(const Offer*,unsigned count) noexcept;
private:
    double saved_{};
};
Bitmap finish(unsigned width,unsigned height,const uint32_t* premultiplied); // from GDI or Direct2D
bool upload(ID3D11Device*,const Bitmap&,ID3D11ShaderResourceView** out) noexcept;
void errand(std::function<void()>);        // work for the capture worker that needs no graphics device
struct Core;
} // namespace feed

// Where the capture gave up, for the log: a step and the answer of Windows.
struct CaptureTrouble{std::atomic<const char*> step{};std::atomic<long> code{};};
inline CaptureTrouble captureTrouble;
class WindowCapture{
public:
    static constexpr unsigned most=maxPanes+maxTiles+3;      // wishes
    WindowCapture()=default;
    ~WindowCapture() {stop();}
    WindowCapture(const WindowCapture&)=delete;
    WindowCapture& operator=(const WindowCapture&)=delete;
    // False: not in this session. That is known a moment after the first call.
    bool start(LUID adapter) noexcept;
    void stop() noexcept;                                    // at most 600 ms
    void refresh() noexcept;                                 // build a new List soon
    List list() const noexcept;
    void front(HWND) noexcept;                               // headset thread, from the read it does anyway
    void wish(const Wish*,unsigned count) noexcept;
    void renew(Id) noexcept;                                 // M2: a new frame even if nothing changes
    void popups(const Real&,HMONITOR) noexcept;              // M2: id 0 ends the monitor session
    // For tests. Without a thread they call step() themselves, which returns
    // the time in ms until there is something to do, below 1 while the
    // graphics card is still busy.
    bool start(LUID adapter,std::shared_ptr<feed::Desktop>,bool threaded=true) noexcept;
    double step() noexcept;
    class Reader{                                            // headset thread, headset device
    public:
        void update(WindowCapture&,ID3D11Device*,ID3D11DeviceContext*,unsigned ease) noexcept;
        Picture window(Id) const noexcept;                   // the small picture until the first real one is there
        Picture thumb(HWND) const noexcept;
        Picture icon(HWND) const noexcept;
        Picture popup(unsigned) const noexcept;
        void forget(Id) noexcept;
    private:
        struct Kept;
        std::shared_ptr<Kept> kept_;
    };
private:
    std::shared_ptr<feed::Core> core_;
    std::thread thread_;
    Wish asked_[most]{};                                     // headset thread
    unsigned askedCount_{};
    HWND front_{};
    bool spent_{};
    feed::Core& core();
};
} // namespace vr::pane
