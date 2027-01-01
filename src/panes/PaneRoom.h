#pragma once
#include "Board.h"
#include "DeskWorker.h"
#include "PaneLook.h"
#include "PaneText.h"
#include "Ring.h"
#include "RoomEye.h"
#include "Shelf.h"
#include "../FocusNotice.h"
#include "../Settings.h"

// Ties the parts together on the headset thread. Package E.
namespace vr::pane {
// The open windows of the desktop as cards. Nothing else knows Switcher.
class Row{
public:
    static constexpr unsigned most=maxTiles+1;
    void open(std::vector<Entry> list,const View&,uint64_t now,bool pinned,const HudPlacement&);
    void step(int by) noexcept {cards_.step(by);}
    void close(uint64_t now) noexcept {cards_.close(now);}
    void tick(const View&,float curve,float distance,uint64_t now,float dt) noexcept;
    bool active() const noexcept {return cards_.active();}   // takes input
    bool visible() const noexcept {return cards_.visible();} // also while it fades away
    const Entry* selected() const noexcept;
    const Entry* at(Id item) const noexcept;                 // of a card, by the id of its item
    bool chosen(Id item) const noexcept {return cards_.selected()==int(item)-1;}
    const Item* items() const noexcept {return items_;}      // cards first, the unseen strip last. After tick()
    unsigned count() const noexcept {return count_;}
    unsigned ahead(const Entry* (&out)[2]) const noexcept;   // the next ones to the right, for their pictures
    void draw(PanePainter&,const Dressed*,const Picture& hint) const noexcept; // one for every item
private:
    Switcher cards_;
    std::vector<Entry> list_;                                // as it was at the opening
    Item items_[most]{};
    unsigned count_{};
};

class PaneRoom{
public:
    struct Report{                         // counts only. Never a title or a program
        bool on{},failed{};
        const char* reason{};              // a fixed text
        unsigned open{},opened{},peak{};
    };
    PaneRoom()=default;
    ~PaneRoom() {stop();}
    PaneRoom(const PaneRoom&)=delete;
    PaneRoom& operator=(const PaneRoom&)=delete;

    // Once per headset frame, right after the wait for the display.
    struct Beat{const Settings* settings{};
                bool wanted{};             // switched on, and VR is not ending
                bool shows{};              // True VR is on display
                HWND game{};bool lost{};uint64_t now{};
                bool allowRoom{};};       // headset offers alpha in a focused Depth session
    void beat(const Beat&) noexcept;

    // Once per pair, when both eyes are known and before the first is drawn.
    struct Pair{const Eye *left{},*right{};const Settings* settings{};
                HudPlacement hud{};unsigned eyeWidth{};
                int64_t display{};uint64_t now{}; // ns, and GetTickCount64
                bool pointer{};            // the live world with the 3D pointer
                bool menus{};              // add-on windows are drawn in front of it, behind ours
                bool gold{};float u{},v{}; // the hand's pixel under the ordinary pointer
                bool menuHand{};           // physical client pixel while the add-on owns the mouse
                bool notice{};             // the line about lost focus is on display
                unsigned ease{};LUID adapter{};
                ID3D11Device* device{};ID3D11DeviceContext* ctx{};
                bool theater{};};         // live game theater with a valid aperture
    void update(const Pair&) noexcept;
    void stop() noexcept;                  // no thread, no hook, no parked cursor. Safe to repeat
    void fail(const char* why) noexcept;   // off for this session

    bool busy() const noexcept {return !shelf_.all().empty() || opening_.on || row_.visible();}
    bool panelShown() const noexcept {return row_.visible();}
    // Something is drawn for this pair, so every pointer comes last.
    bool drawn() const noexcept {return shown_;}
    // What the lost focus notice should say, and how near it has to hang.
    void words(FocusNotice::Input&) const noexcept;
    Report report() const noexcept;

    // One eye.
    struct Target{PanePainter* painter{};ID3D11DeviceContext* ctx{};ID3D11RenderTargetView* rt{};
                  unsigned w{},h{};const Eye* eye{};float worldScale{1};};
    void windows(const Target&) const noexcept;
    void panel(const Target&) const noexcept;
    void roomButton(const Target&) const noexcept;
    bool allowsRoom() const noexcept {return allowRoom_;}
    bool roomView() const noexcept {return allowRoom_ && scene_.eye.valid() && eye_.on();}
    // Our own pointer: beyond the game's rectangle, or on something of ours.
    // The ordinary one stays away while it is on.
    struct Pointer{bool on{},dim{};Sight sight{};float range{},red{};bool gameSheet{};};
    const Pointer& pointer() const noexcept {return pointer_;}

    // For tests: windows that exist only in the test, and an error inside.
    using Desktop=std::shared_ptr<feed::Desktop>(*)();
    inline static std::atomic<Desktop> testDesktop{};
    inline static std::atomic<bool> testFailure{};
private:
    void rest(uint64_t now) noexcept;      // nothing of ours is on display
    void home() noexcept;                  // the pointer belongs to the game again
    bool capture(LUID adapter);
    void ask(bool pinned,int by,const Pair&);
    void shut(uint64_t now) noexcept;
    void choose(const Entry&,const Pair&);
    void events(const Pair&);
    void take(const Event&,const Pair&);
    void answers(uint64_t now) noexcept;
    void follow(const Pair&,float dt);     // list, sizes and places of the windows
    void publish(const Pair&) noexcept;
    void wishes() noexcept;
    void dress(const Pair&,float dt);

    InputThread input_;
    DeskWorker desk_;
    WindowCapture capture_;
    WindowCapture::Reader reader_;
    PaneText text_;
    Row row_;
    Shelf shelf_;
    Ring ring_;
    RoomEye eye_;
    bool allowRoom_{},localOnly_{};
    View view_{};
    Pane sheet_{};
    Scene scene_{};
    Hand hand_{};
    Focus focus_{};                        // a window has the keyboard
    Real real_{};                          // that window on the desktop, with its menus
    Id menus_[maxPopups]{};                // whose pictures we have
    bool using_() const noexcept {return focus_.mode==Mode::Entering || focus_.mode==Mode::Using || focus_.mode==Mode::Returning;}
    Hit under_{};                          // the pointer is on this
    Pointer pointer_{};
    struct Opening{bool on{},pinned{},chosen{};int steps{};uint64_t since{};List old;} opening_;
    struct Lit{Id id{};Glow glow{};} lit_[maxPanes]{};
    Dressed windows_[maxPanes]{},cards_[Row::most]{};
    Picture hint_{},plain_{};
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> plainView_;
    Refusal homeWhy_{};
    Id pressed_{};                         // the card under the button
    int wheel_{};
    unsigned idle_{};                      // headset frames since the last pair
    int64_t display_{};
    uint64_t updated_{},listed_{},cardsAt_{};
    float curve_{},hudNear_{HudPlacement::distance};
    bool started_{},capturing_{},awake_{},lost_{},shown_{},failed_{},pinned_{};
    const char* reason_{};
    char trouble_[200]{};
    unsigned opened_{},peak_{};
};
} // namespace vr::pane
