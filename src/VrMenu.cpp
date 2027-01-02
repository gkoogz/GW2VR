#include "VrMenu.h"
#include "Brand.h"
#include "HudPlacement.h"
#include "panes/InputThread.h"
#include "imgui.h"
#include "imgui_internal.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace vr {
namespace {
const ImVec4 mint{.40f,.88f,.78f,1.f},amber{1.f,.71f,.39f,1.f},soft{.62f,.67f,.72f,1.f},ink{.92f,.94f,.95f,1.f};
constexpr auto clampSlider=ImGuiSliderFlags_AlwaysClamp;
constexpr ImGuiWindowFlags quiet=ImGuiWindowFlags_NoDecoration|ImGuiWindowFlags_NoSavedSettings|
    ImGuiWindowFlags_NoFocusOnAppearing|ImGuiWindowFlags_NoBringToFrontOnFocus|ImGuiWindowFlags_NoNav|ImGuiWindowFlags_NoMove;

// The context can belong to another add-on host. Set every colour we rely
// on and give all of them back.
struct Look {
    int colors{},vars{};
    void color(ImGuiCol at,ImVec4 c) {ImGui::PushStyleColor(at,c);++colors;}
    template<class T> void var(ImGuiStyleVar at,T v) {ImGui::PushStyleVar(at,v);++vars;}
    Look() {
        const float em=ImGui::GetFontSize();
        // Whole pixels, or ImGui adds a scroll bar for the missing half.
        const auto px=[&](float x,float y) {return ImVec2(std::round(em*x),std::round(em*y));};
        const ImVec4 field{.13f,.17f,.22f,1.f},over{.17f,.27f,.31f,1.f},press{.08f,.36f,.33f,1.f};
        color(ImGuiCol_Text,ink);color(ImGuiCol_TextDisabled,soft);
        color(ImGuiCol_WindowBg,{.055f,.070f,.092f,.95f});color(ImGuiCol_PopupBg,{.075f,.094f,.122f,.98f});
        color(ImGuiCol_Border,{.22f,.29f,.34f,.9f});
        color(ImGuiCol_TitleBg,{.055f,.070f,.092f,1.f});color(ImGuiCol_TitleBgActive,{.075f,.115f,.135f,1.f});
        color(ImGuiCol_FrameBg,field);color(ImGuiCol_FrameBgHovered,over);color(ImGuiCol_FrameBgActive,press);
        color(ImGuiCol_Button,field);color(ImGuiCol_ButtonHovered,over);color(ImGuiCol_ButtonActive,press);
        color(ImGuiCol_Header,field);color(ImGuiCol_HeaderHovered,over);color(ImGuiCol_HeaderActive,press);
        color(ImGuiCol_CheckMark,mint);color(ImGuiCol_SliderGrab,{.30f,.68f,.61f,1.f});color(ImGuiCol_SliderGrabActive,mint);
        color(ImGuiCol_Separator,{.19f,.25f,.30f,1.f});
        color(ImGuiCol_Tab,{.075f,.094f,.122f,1.f});color(ImGuiCol_TabHovered,over);color(ImGuiCol_TabActive,{.05f,.37f,.32f,1.f});
        color(ImGuiCol_TabUnfocused,{.075f,.094f,.122f,1.f});color(ImGuiCol_TabUnfocusedActive,{.05f,.37f,.32f,1.f});
        var(ImGuiStyleVar_WindowPadding,px(.8f,.7f));
        var(ImGuiStyleVar_FramePadding,px(.5f,.28f));
        var(ImGuiStyleVar_ItemSpacing,px(.5f,.45f));
        var(ImGuiStyleVar_ItemInnerSpacing,px(.45f,.3f));
        var(ImGuiStyleVar_WindowRounding,5.f);var(ImGuiStyleVar_FrameRounding,3.f);
        var(ImGuiStyleVar_PopupRounding,4.f);var(ImGuiStyleVar_GrabRounding,3.f);var(ImGuiStyleVar_TabRounding,3.f);
        var(ImGuiStyleVar_WindowBorderSize,1.f);var(ImGuiStyleVar_Alpha,1.f);
        var(ImGuiStyleVar_ButtonTextAlign,ImVec2(.5f,.5f));
    }
    ~Look() {ImGui::PopStyleColor(colors);ImGui::PopStyleVar(vars);}
    Look(const Look&)=delete;
    Look& operator=(const Look&)=delete;
};

void tip(const char* text) {
    if(!text || !ImGui::IsItemHovered()) return;
    ImGui::BeginTooltip();
    ImGui::PushTextWrapPos(ImGui::GetFontSize()*24.f);
    ImGui::TextUnformatted(text);
    ImGui::PopTextWrapPos();
    ImGui::EndTooltip();
}
void note(const char* text,ImVec4 color=soft) {
    ImGui::PushStyleColor(ImGuiCol_Text,color);
    ImGui::TextWrapped("%s",text);
    ImGui::PopStyleColor();
}
void section(const char* text,bool first=false) {
    if(!first) {ImGui::Spacing();ImGui::Separator();ImGui::Spacing();}
    ImGui::TextColored(mint,"%s",text);
}
bool check(const char* label,bool& value,const char* help) {
    const bool changed=ImGui::Checkbox(label,&value);
    tip(help);
    return changed;
}
// Name on the left, control on the right, always at the same place.
void field(const char* label,const char* help) {
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(label);
    tip(help);
    ImGui::SameLine(ImGui::GetFontSize()*11.f);
    ImGui::SetNextItemWidth(-1);
}
bool slide(const char* label,float& value,float low,float high,const char* format,const char* help) {
    field(label,help);
    ImGui::PushID(label);
    const bool changed=ImGui::SliderFloat("##value",&value,low,high,format,clampSlider);
    ImGui::PopID();
    tip(help);
    return changed;
}
bool pick(const char* label,unsigned& value,const char* const items[],int count,const char* help) {
    field(label,help);
    ImGui::PushID(label);
    int at=int(value);
    const bool changed=ImGui::Combo("##value",&at,items,count);
    if(changed) value=unsigned(at);
    ImGui::PopID();
    tip(help);
    return changed;
}
bool tinted(const char* label,ImVec2 size,ImVec4 base,ImVec4 text) {
    const auto lit=[&](float by) {return ImVec4(std::min(base.x*by,1.f),std::min(base.y*by,1.f),std::min(base.z*by,1.f),base.w);};
    ImGui::PushStyleColor(ImGuiCol_Button,base);
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,lit(1.15f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive,lit(.85f));
    ImGui::PushStyleColor(ImGuiCol_Text,text);
    const bool clicked=ImGui::Button(label,size);
    ImGui::PopStyleColor(4);
    return clicked;
}
// Red while VR can be stopped, plain while it is already stopping.
bool stopButton(bool stopping,ImVec2 size) {
    if(stopping) return ImGui::Button("Stopping...",size);
    return tinted("Stop VR",size,{.70f,.15f,.15f,1.f},{1.f,1.f,1.f,1.f});
}
bool recenterButton(ImVec2 size) {return tinted("Recenter",size,{.87f,.68f,.16f,1.f},{.10f,.08f,.02f,1.f});}

void updatePage(const pro::View& v,MenuWish& out) {
    using pro::Action;
    using pro::Update;
    section("GW2VR updates",true);
    const auto installed=v.installed,latest=v.latest;
    if(installed.valid())
        ImGui::Text("Installed version %u.%u.%u.%u",installed.major,installed.minor,installed.patch,installed.build);
    else note("Installed version unavailable.");
    switch(v.update) {
    case Update::Manual:break;
    case Update::Checking:note(latest.newerThan(installed)?"Preparing the verified update...":"Checking for updates...");break;
    case Update::Current:note("You're up to date.",mint);break;
    case Update::Available:
        if(latest.newerThan(installed))
            ImGui::TextColored(mint,"Update available   %u.%u.%u.%u",latest.major,latest.minor,latest.patch,latest.build);
        else note("Could not confirm a newer version.",amber);
        break;
    case Update::Scheduled:note("Update scheduled. Close Guild Wars 2 and let setup finish before restarting. Check the installed version here when you return.",mint);break;
    case Update::Unconfirmed:note("Setup couldn't confirm it was ready. Close Guild Wars 2 and run the new GW2VR-Setup.exe manually.",amber);break;
    case Update::Failed:note("Could not complete the update. Your installed copy is unchanged.",amber);break;
    case Update::Unverified:note("The update signature could not be verified. Installation is blocked.",amber);break;
    }
    if(v.allows(Action::InstallOnExit)) {
        if(ImGui::Button("Install when I exit GW2"))out.pro=Action::InstallOnExit;
    } else if(v.allows(Action::CheckUpdate)) {
        if(ImGui::Button("Check for updates"))out.pro=Action::CheckUpdate;
    } else if(v.update==Update::Manual || v.update==Update::Available)
        note("To update manually, close Guild Wars 2 and run a newer GW2VR-Setup.exe.");

    if(!v.preview && !v.enabled())return;
    section("Pro Forever");
    ImGui::TextWrapped("VR is free with unlimited play.");
    if(v.access==pro::Access::ProForever) {
        note("Pro Forever is active. You have Alt+Tab multitasking in VR.",mint);
    } else if(v.access==pro::Access::Existing) {
        note("You already have Alt+Tab multitasking in VR. No purchase is needed.",mint);
    } else if(v.preview) {
        note("Multitasking is included in this build. Purchases aren't available yet.");
        note("Pro Forever is planned as a one-time $9.99 purchase for Alt+Tab multitasking and every future GW2VR feature.");
    } else if(v.access==pro::Access::Free) {
        note("You're using the free version.");
        if(v.offer()) {
            ImGui::TextWrapped("Pro Forever includes every current and future GW2VR feature for $9.99 once. No subscription or license expiry.");
            note("Get Alt+Tab multitasking in VR. Stripe handles checkout and your license key goes to your checkout email.");
            if(v.purchaseFailed)note("Could not open checkout. You can try again.",amber);
            if(v.allows(Action::Purchase) && ImGui::Button("Get Pro Forever"))out.pro=Action::Purchase;
        } else if(!v.canPurchase)note("Purchases are unavailable.");
    } else if(v.activation==pro::Activation::Idle)
        note("License status unavailable. You can keep playing.",amber);
    if(v.access==pro::Access::ProForever)note("Your license covers every current and future GW2VR feature forever.");
    if(v.owned())note("Find your windows under Interface > Desktop windows.");

    if(v.activation!=pro::Activation::Idle || v.allows(Action::Activate)) {
        section("Activation");
        switch(v.activation) {
        case pro::Activation::Idle:break;
        case pro::Activation::Checking:note("Checking the license file...");break;
        case pro::Activation::Unsigned:note("This license file is unsigned. Your access hasn't changed.",amber);break;
        case pro::Activation::Invalid:note("This license could not be verified. Your access hasn't changed.",amber);break;
        case pro::Activation::Unavailable:note("Activation is unavailable. Please try again later.",amber);break;
        case pro::Activation::ReadError:note("Could not read the selected file. Try saving it locally first.",amber);break;
        }
        if(v.allows(Action::Activate)) {
            note("Already own Pro Forever? Select the .gw2vrlicense file from your email.");
            if(ImGui::Button("Activate from file..."))out.pro=Action::Activate;
        }
    }
}

bool wide(const char* label,bool on,ImVec2 size,bool marked=false) {
    ImGui::PushStyleColor(ImGuiCol_Button,on ? ImVec4(.04f,.43f,.36f,1.f) : ImVec4(.13f,.17f,.22f,1.f));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered,on ? ImVec4(.06f,.49f,.41f,1.f) : ImVec4(.17f,.27f,.31f,1.f));
    ImGui::PushStyleColor(ImGuiCol_Border,ImVec4(.30f,.68f,.61f,1.f));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize,marked ? 1.f : 0.f);
    const bool clicked=ImGui::Button(label,size);
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(3);
    return clicked;
}
constexpr const char* modeTexts[]{
    "The game stays on a wide 3D screen at your desk.",
    "Stand in the world. Looking around moves you around your character.",
    "Stand in the world, always behind your character. Scroll to zoom.",
    "The screen stays put. Turn your head to orbit the camera inside it.",
    "Turn your head to orbit your character. GW2 supplies the center and True VR fills the edges.",
    "Drag to turn the game camera. Turn your head to look past the game view into the True VR surround."};
static_assert(std::size(modeTexts)==playModes.size());
constexpr const char* primaryName(Mode mode) noexcept {
    return hybridMode(mode)?"True Depth":theaterMode(mode)?"Depth":"True VR";
}
// Dynamic resolution as the menu shows it: 0 off, 1 light, 2 medium, 3 strong.
unsigned dynamic(const Settings& s) {return s.adaptiveWorld ? s.dynamicLevel : 0;}
void dynamic(Settings& s,unsigned level) {
    s.adaptiveWorld=level!=0;
    if(level) s.dynamicLevel=level;
}

// The saved pair is authoritative. No third "preset" setting, no conversion
// of older profiles, and no side effects when the user just opens the page.
struct Timing {
    unsigned pace,light;
    bool selected(const Settings& s) const {
        return s.sceneryPace==pace && s.sceneryLighting==light;
    }
    bool apply(Settings& s) const {
        if(selected(s)) return false;
        s.sceneryPace=pace;
        s.sceneryLighting=light;
        return true;
    }
};
constexpr Timing original{0,0},animation{2,2},everyday{0,2};
struct Choice {const char* label; const char* detail;};
bool option(const Choice& choice,bool selected) {
    const bool clicked=ImGui::RadioButton(choice.label,selected);
    const float indent=ImGui::GetFrameHeight()+ImGui::GetStyle().ItemInnerSpacing.x;
    ImGui::Indent(indent);
    note(choice.detail);
    ImGui::Unindent(indent);
    return clicked && !selected;
}
void sceneryOptions(Settings& s,const MenuView& v,MenuWish& out) {
    if(option({"Everyday (recommended)","Get new scenery at full speed. Reuse lighting only while it saves time."},everyday.selected(s)))
        out.changed|=everyday.apply(s);
    if(option({"Original timing","Light each new view from scratch. Try this if leaves or highlights shimmer."},original.selected(s)))
        out.changed|=original.apply(s);
    if(option({"Favor character animation","Spend more time on poses while still. New scenery and brief effects can appear late."},animation.selected(s)))
        out.changed|=animation.apply(s);

    const bool custom=!original.selected(s) && !animation.selected(s) && !everyday.selected(s);
    if(custom) {
        constexpr const char* pace[]{"Collect scenery at full speed.","Wait a little between scenery updates when still.","Allow longer gaps between scenery updates when still."};
        constexpr const char* light[]{"Recalculate lighting every frame.","Try reusing lighting even if it slows the game.","Reuse lighting when it helps."};
        ImGui::TextColored(mint,"Custom timing");
        ImGui::TextWrapped("%s %s",pace[std::min(2u,s.sceneryPace)],light[std::min(2u,s.sceneryLighting)]);
    }
    if(s.sceneryPace)note("Moving, fighting or turning quickly restores full scenery updates.");
    if(s.sceneryLighting && renderingGeometry(v.running) && v.scenerySupply<scenery::SceneryBudget::medium)
        note("Low memory. Lighting is being calculated every frame.",amber);
    else if(renderingGeometry(v.running) && v.state.worldReady && !original.selected(s)) {
        if(!v.scenery.ready || out.changed)note("Checking how the game uses these settings...",mint);
        else {
            const auto light=v.scenery.light;
            const char* updates=s.sceneryPace ? (v.scenery.delayed ?
                "some scenery updates waited" : "scenery updated normally") : "scenery ran at full speed";
            const char* action=light==SceneryFeedback::Light::Reused ? "lighting was reused" :
                light==SceneryFeedback::Light::Checking ? "lighting reuse was tested" : "lighting was recalculated";
            ImGui::PushStyleColor(ImGuiCol_Text,mint);
            ImGui::TextWrapped("Last check - %s and %s.",updates,action);
            ImGui::PopStyleColor();
        }
    }
    if(!ImGui::TreeNodeEx("Adjust scenery and lighting separately",ImGuiTreeNodeFlags_SpanAvailWidth)) return;
    section("When to collect new scenery",true);
    note("The game can send new character poses between full views of the world.");
    constexpr Choice refresh[]{
        {"Full speed (recommended)","Collect the next view as soon as possible."},
        {"Balanced","Wait a little while still. A smaller gain for animations with less delay for scenery."},
        {"Favor characters","Wait longer while still. New objects or brief effects can arrive late."}};
    for(unsigned n:{0u,1u,2u}) if(option(refresh[n],s.sceneryPace==n))
        out.changed|=Timing{n,s.sceneryLighting}.apply(s);
    section("How to light the same scenery");
    note("Between updates your eyes still get a new view. Reusing light on unchanged surfaces can save work but uses more graphics memory.");
    constexpr Choice lighting[]{
        {"Every frame","Recalculate light for every view. Try this if leaves or highlights shimmer."},
        {"Per scene (test only)","Try reusing light even when slower. Use only to compare performance."},
        {"Automatic (recommended)","Stop reusing light if it slows the game."}};
    for(unsigned n:{0u,2u,1u}) if(option(lighting[n],s.sceneryLighting==n))
        out.changed|=Timing{s.sceneryPace,n}.apply(s);
    ImGui::TreePop();
}
void otherExperiments(Settings& s,const MenuView& v,MenuWish& out) {
    const auto& head=v.state.head;
    const bool pending=v.busy && !head.failed && head.active!=s.headThread;
    out.changed|=check("Smooth head motion",s.headThread,nullptr);
    note("On (recommended). Update your view as you turn between world frames. Fast turns can reveal gaps near the edges.");
    if(head.failed)
        note(("Off for this session. "+(head.reason?*head.reason:std::string())).c_str(),amber);
    else if(!pending && head.active && head.serial)
        ImGui::TextDisabled("Headset %.0f/s, new stereo views %.0f/s",head.shown,head.world);
    note("Changing this requires stopping and starting VR.");
    out.changed|=check("Smooth character motion",s.smoothMotion,nullptr);
    note("On (recommended). Interpolates character poses to greatly increase the framerate of your player character. May cause occasional distortion.");
    out.changed|=check("Prepare the next scene early",s.sceneSlots,nullptr);
    note("Off (recommended). Overlap two captures. This uses more memory and can add input delay. Try it if scenery falls behind while moving.");
    out.changed|=check("Keep scenery outside the view",s.keepScenery,nullptr);
    note("On (recommended). Remember buildings and terrain to fill gaps as you turn. Changed objects can linger briefly.");
}
} // namespace

const char* modeName(Mode m) {
    constexpr const char* names[]{"Depth","True VR Orbit","True VR Fixed","Depth Orbit","True Depth","True Depth Fixed"};
    static_assert(std::size(names)==playModes.size());
    return names[unsigned(validMode(unsigned(m)))];
}

Settings restored(const Settings& old) {
    Settings s;
    s.recommended(true);
    s.immersive=true;
    s.renderScale=.70f;
    s.keys=old.keys;s.unknown=old.unknown;
    s.mode=old.mode;s.cameraOrigin=old.cameraOrigin;
    s.orbitBeforeTrueDepth=old.orbitBeforeTrueDepth;s.trueDepthOrbit=old.trueDepthOrbit;
    s.autoStart=old.autoStart;s.quickMenu=old.quickMenu;
    s.showIcon=old.showIcon;s.iconPlace=old.iconPlace;s.iconSlots=old.iconSlots;
    s.iconX=old.iconX;s.iconY=old.iconY;s.interfaceScale=old.interfaceScale;
    s.monitorX=old.monitorX;s.monitorY=old.monitorY;
    return s;
}

void VrMenu::closed(Hotkeys& keys) noexcept {
    if(waiting_>=0) keys.ignore();
    waiting_=clash_=-1;
    keyNote_=nullptr;
    dragged_=dragged_ && ImGui::IsMouseDown(0);
}

void VrMenu::window(bool& open,Settings& s,const MenuView& v,Hotkeys& hot,MenuWish& out) {
    const Look look;
    const float em=ImGui::GetFontSize();
    const auto screen=ImGui::GetIO().DisplaySize;
    const float edge=std::min(12.f,em);
    const char* updates=v.pro.preview || v.pro.enabled()?"Update / Pro Mode":"Update";
    const float extra=v.trueVr && v.pro.visible()?ImGui::CalcTextSize(updates).x+em:0.f;
    const float width=std::max(1.f,std::min(em*33.f+extra,screen.x-2*edge));
    const float height=std::max(1.f,screen.y-2*edge);
    ImGui::SetNextWindowPos({60.f,90.f},ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowSizeConstraints({width,0},{width,height});
    if(brand::begin(open,v.pro)) {
        // The window can grow downwards on a tab change or be left on a
        // larger monitor. Keep all four sides reachable, including the X.
        const auto at=ImGui::GetWindowPos(),size=ImGui::GetWindowSize();
        const ImVec2 within{std::clamp(at.x,edge,std::max(edge,screen.x-size.x-edge)),
                            std::clamp(at.y,edge,std::max(edge,screen.y-size.y-edge))};
        if(at.x!=within.x || at.y!=within.y)ImGui::SetWindowPos(within);
        // The bar and its tabs must agree on the padding, or names are cut.
        const ImVec2 tight(std::round(em*.36f),std::round(em*.3f));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,tight);
        const bool tabs=ImGui::BeginTabBar("##Tabs",ImGuiTabBarFlags_NoTooltip);
        ImGui::PopStyleVar();
        if(tabs) {
            bool keysShown=false;
            unsigned index=0;
            const auto page=[&](const char* name,auto&& body,bool select=false) {
                auto& previous=pageHeights_[index++];
                ImGui::PushStyleVar(ImGuiStyleVar_FramePadding,tight);
                const bool shown=ImGui::BeginTabItem(name,nullptr,select?ImGuiTabItemFlags_SetSelected:0);
                ImGui::PopStyleVar();
                if(!shown) return;
                ImGui::Spacing();
                // Each tab owns its scroll offset. Only the options scroll,
                // leaving the tabs and the same live readings in reach.
                auto* root=ImGui::GetCurrentWindow();
                const auto pageId=root->IDStack.back();
                const float reserve=footerHeight_>0?footerHeight_:em*11.f;
                const float available=std::max(4*em,height-ImGui::GetCursorPosY()-reserve-
                    root->WindowPadding.y-ImGui::GetStyle().ItemSpacing.y-2);
                const float bodyHeight=std::min(available,previous>0?previous:available);
                if(ImGui::BeginChild("##options",{0,std::floor(bodyHeight)},false,ImGuiWindowFlags_NoBackground)) {
                    // Keep the existing widget IDs and expanded sections.
                    ImGui::PushOverrideID(pageId);
                    ImGui::SetStateStorage(root->DC.StateStorage);
                    body();
                    const auto& dc=ImGui::GetCurrentWindow()->DC;
                    previous=std::ceil(dc.CursorMaxPos.y-dc.CursorStartPos.y)+1;
                    ImGui::PopID();
                }
                ImGui::EndChild();
                const float bottom=ImGui::GetCursorPosY();
                section("Performance");
                performance(s,v,out);
                if(v.saveError)note("Your settings could not be saved.",amber);
                footerHeight_=ImGui::GetCursorPosY()-bottom;
                ImGui::EndTabItem();
            };
            page("Start",[&]{start(s,v,out);});
            page("Picture",[&]{picture(s,v,out);});
            if(v.trueVr) {
                page("Interface",[&]{hudPage(s,v,out);});
                page("Mouse",[&]{mouse(s,v,out);});
            }
            page("Keys",[&]{keysShown=true;keys(s,hot,out,v.pro.windowsAllowed());});
            page("Advanced",[&]{advanced(s,v,out);});
            if(v.pro.visible())page(updates,[&]{openPro_=false;updatePage(v.pro,out);},openPro_);
            else openPro_=false;
            ImGui::EndTabBar();
            if(!keysShown) closed(hot);
        }
    }
    ImGui::End();
    if(!open) closed(hot);
}

void VrMenu::reminder(const MenuView& v,MenuWish& out) {
    using pro::Action;
    if(!v.pro.allows(Action::Dismiss) || out.pro!=Action::None)return;
    const Look look;
    const auto screen=ImGui::GetIO().DisplaySize;
    const float em=ImGui::GetFontSize(),edge=em;
    if(screen.x<22*em || screen.y<12*em)return;
    const float width=std::min(24*em,screen.x-2*edge);
    ImGui::SetNextWindowPos({screen.x-width-edge,edge});
    ImGui::SetNextWindowSizeConstraints({width,0},{width,screen.y-2*edge});
    if(ImGui::Begin("##GW2VRPro",nullptr,quiet|ImGuiWindowFlags_AlwaysAutoResize)) {
        brand::row(v.pro,ImGui::GetContentRegionAvail().x);
        ImGui::TextColored(mint,"Keep playing VR for free");
        ImGui::TextWrapped("Pro Forever adds Alt+Tab multitasking in VR for $9.99 once.");
        const float half=std::floor((ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)*.5f);
        if(wide("Dismiss",true,{half,0}))out.pro=Action::Dismiss;
        ImGui::SameLine();
        if(ImGui::Button("Details",{-1,0})) {
            openPro_=true;
            out.pro=Action::Details;
        }
    }
    ImGui::End();
}

void VrMenu::start(Settings& s,const MenuView& v,MenuWish& out) {
    const float em=ImGui::GetFontSize(),gap=ImGui::GetStyle().ItemSpacing.x;
    ImGui::TextColored(v.tone==MenuView::Tone::Warn ? amber : v.tone==MenuView::Tone::Good ? mint : ink,"%s",v.title.c_str());
    if(!v.text.empty()) note(v.text.c_str());
    ImGui::Spacing();
    if(v.trueVr) {
        const auto current=validMode(v.running<0?s.mode:unsigned(v.running));
        const bool theater=theaterMode(current);
        auto choices=primaryModes(current,s.orbitBeforeTrueDepth,s.trueDepthOrbit);
        // A failed geometry start can leave ordinary Depth running. Keep
        // that screen unsteered while restoring the saved True VR choice.
        if(current==Mode::Depth && s.isTrueDepth())
            choices.front()=playMode(false,s.orbitBeforeTrueDepth);
        const float room=ImGui::GetContentRegionAvail().x;
        const float column=(room-2*gap)/3;
        const bool row=column>=ImGui::CalcTextSize("True Depth").x+2*ImGui::GetStyle().FramePadding.x;
        const ImVec2 size{row?column:room,em*1.94f};
        for(const auto choice:choices) {
            if(row && choice!=choices.front())ImGui::SameLine();
            if(wide(primaryName(choice),v.running>=0 && choice==current,size,v.running<0 && choice==current))
                out.mode=int(choice);
        }
        const bool hybrid=hybridMode(current);
        bool orbit=orbits(current);
        if(check("Orbit",orbit,hybrid?"Turn on to steer GW2 with your head. Turn off for mouse control.":
                  "Keep this choice when switching between Depth and True VR."))
            out.prefer=int(withOrbit(current,orbit));
        note(modeTexts[unsigned(withOrbit(current,orbit))]);
        if(orbit) {
            auto& sensitivity=hybrid?s.trueDepthOrbitSensitivity:theater?s.depthOrbitSensitivity:s.orbitSensitivity;
            ImGui::PushID(hybrid?"True Depth orbit":theater?"Depth orbit":"True VR orbit");
            out.changed|=slide("Orbit sensitivity",sensitivity,25.f,200.f,"%.0f%%",
                "100% uses the original response. Mouse turning speed is unchanged.");
            ImGui::PopID();
            note(hybrid?"Changes how far your head turns the GW2 camera. Both views stay together.":
                 theater?"Saved for Depth. Changes how far the camera turns inside the screen.":
                 "Saved for True VR. Changes your path around the character. Head tracking stays one to one.");
        }
    } else if(!v.busy) {
        if(wide("Start VR",true,{-1,em*2.4f})) out.mode=int(Mode::Depth);
    }
    if(v.busy) {
        const float w=(ImGui::GetContentRegionAvail().x-gap)*.5f;
        if(recenterButton({w,em*1.9f})) out.recenter=true;
        if(s.keys[size_t(KeyAction::Recenter)]) tip(("Face forward and press this, or "+Hotkeys::name(s.keys[size_t(KeyAction::Recenter)])+".").c_str());
        ImGui::SameLine();
        if(stopButton(v.stopping,{-1,em*1.9f})) out.stop=true;
    }
    if(!v.trueVr) {
        bool flat=!s.immersive;
        if(check("Flat screen",flat,"Play on a virtual screen with your usual camera and controls.")) {s.immersive=!flat;out.changed=true;}
    }
    ImGui::Spacing();
    out.changed|=check("Start VR when a headset is connected",s.autoStart,
        "Starts the mode you used last, a few seconds after GW2 is open and in front. Stop VR keeps it off until the headset was away.");
    out.changed|=check("Quick menu at character select",s.quickMenu,"A small Start VR button before you enter the world.");
}

void VrMenu::performance(Settings& s,const MenuView& v,MenuWish& out) {
    const auto& p=v.perf;
    if(!p.valid) note(v.busy ? "Measuring..." : "The numbers appear while VR is running.");
    else {
        // Leave a visible gutter even at the smallest desktop font, where
        // the frame padding takes a larger share of a character's width.
        const float at=std::max(ImGui::GetFontSize()*8.f,ImGui::GetCursorPosX()+
            ImGui::CalcTextSize("Graphics card").x+ImGui::GetStyle().ItemSpacing.x);
        const auto line=[&](const char* name,bool bad,const char* format,auto... values) {
            ImGui::TextColored(soft,"%s",name);
            ImGui::SameLine(at);
            char text[96];
            std::snprintf(text,sizeof text,format,values...);
            ImGui::TextColored(bad?amber:ink,"%s",text);
        };
        if(p.display>0) line("Headset",p.slow,"%.0f of %.0f images per second",p.headset,p.display);
        else line("Headset",p.slow,"%.0f images per second",p.headset);
        if(p.trueDepth) {
            line("Center",false,"%.0f new game images per second",p.centerHz);
            line("Surround",false,"%.0f updates per second, %u ms old",p.updates,p.ageMs);
        } else if(p.trueVr) line("World",false,"%.0f updates per second, %u ms old",p.updates,p.ageMs);
        line("Game",false,"%.0f images per second",p.game);
        if(p.gpuMs>0 && p.budgetMs>0) line("Graphics card",p.gpuOver,"%.1f of %.1f ms",p.gpuMs,p.budgetMs);
        if(p.world && p.eye) line("Sharpness",false,"World %u px, menus %u px (%u%%)",p.world,p.eye,p.share());
        switch(p.hint) {
        case PerfView::Hint::Heavy:
            note("This place is too heavy for the graphics card. Lower Shadows and Reflections in GW2.",amber);break;
        case PerfView::Hint::GameLimit:
            note("GW2 runs at a low frame rate, so characters move less smoothly. Look at Frame Limiter in GW2's graphics options.");break;
        case PerfView::Hint::TooSharp:
            if(dynamic(s)<3) {
                if(ImGui::Button("Make it smoother",{-1,ImGui::GetFontSize()*1.9f})) {
                    dynamic(s,dynamic(s)+1);
                    out.changed=true;
                }
                tip("Moves Dynamic resolution one step up. You can change it back under Picture.");
            }
            break;
        default: break;
        }
    }
    bool numbers=s.performance;
    if(check("Show these numbers while playing",numbers,"Shows the performance display on the desktop and in the headset.")) {
        s.performance=numbers;
        out.changed=true;
    }
    if(s.performance && s.iconPlace==2)note("Right-drag the floating numbers to move them.");
}

void VrMenu::picture(Settings& s,const MenuView& v,MenuWish& out) {
    section("Resolution",true);
    out.changed|=resolution_.draw(s,v.state.eyeLimits,v.state.submitted,v.busy && v.state.projected,v.state.resizeFailed);
    ImGui::Spacing();
    const char* levels[DynamicLevel::count];
    for(unsigned i=0;i<DynamicLevel::count;++i) levels[i]=DynamicLevel::of(i).name;
    unsigned level=dynamic(s);
    if(pick("Dynamic resolution",level,levels,int(DynamicLevel::count),
        "Each step gives up more of the picture for speed. The world is drawn smaller only while the graphics card falls behind, then goes back up. The percentage is of the resolution chosen above. Menus, names and the pointer always stay sharp.")) {
        dynamic(s,level);
        out.changed=true;
    }
    // What the chosen level gives up. Two lines are reserved so that
    // another choice does not move the page.
    const float noteY=ImGui::GetCursorPosY();
    note(DynamicLevel::of(level).description(v.busy?v.state.head.active:s.headThread));
    ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY(),noteY+2*ImGui::GetTextLineHeight()+ImGui::GetStyle().ItemSpacing.y));
    if(v.busy && v.state.projected && v.state.worldSize.eye[0].valid()) {
        const auto& world=v.state.worldSize.eye[0];
        ImGui::TextDisabled("Now: world %u x %u, menus %u x %u",world.width,world.height,v.state.width,v.state.height);
    }
    const auto current=validMode(v.running<0?s.mode:unsigned(v.running));
    if(v.trueVr) {
        section("Player camera");
        out.changed|=check("Lock to horizontal axis",s.horizontal,
            "When locked, mouse drags only turn left and right. Head tracking and wheel zoom stay free.");
        if(!s.horizontal && v.mouseFilter)note("Pans stay level. Drag mostly straight up or down with either mouse button to tilt.");
        if(s.horizontal && current==Mode::TrueDepthFixed)
            note("If GW2 tilts the camera, drag left or right to ease back to your previous angle.");
        if(!v.mouseFilter)note("The mouse filter could not start. Vertical drags may still reach GW2.",amber);
        if(hybridMode(current)) {
            note("True Depth follows GW2's camera and scroll zoom. Your offsets are saved for True VR.");
        } else {
            if(theaterMode(current))note("Set these for True VR. Depth uses GW2's camera. Move the screen under Interface.");
            out.changed|=slide("Vertical offset",s.playerHeight,-5.f,5.f,"%+.2f m","Positive raises your viewpoint. The HUD stays at its current height.");
            out.changed|=slide("Angle offset",s.playerPitch,-30.f,30.f,"%+.1f deg","Positive looks up. Negative looks down.");
            if(ImGui::Button("Center camera offsets")) {
                s.playerHeight=s.playerPitch=0;
                out.changed=true;
            }
        }
    }
    section("World");
    out.changed|=slide("World size",s.worldScale,.5f,2.f,"%.2fx","Increase to make the world feel larger. At 2x a 10 cm lean moves you 5 cm in the game. Camera zoom stays the same.");
    if(v.trueVr) {
        const bool theater=theaterMode(current);
        auto& depth=theater?s.depthLayout.stereoDepth:s.stereoDepth;
        int percent=int(depth);
        field("Stereo depth","Changes depth in the game world. Your headset, menus and pointer handle stay at their normal spacing.");
        if(ImGui::SliderInt(theater?"##depthStereo":"##worldStereo",&percent,
                            int(WorldStereo::normal),int(WorldStereo::maximum),"%d%%",clampSlider)) {
            depth=unsigned(percent);
            out.changed=true;
        }
        char summary[192];
        std::snprintf(summary,sizeof summary,"%s Combined stereo effect %.0f%% of normal. "
            "Both sliders apply immediately. A larger world reduces the effect. Look past a nearby object to compare.",
            theater?"Depth and Depth Orbit.":"True VR and True Depth.",100.f*WorldStereo::gain(depth)/s.worldScale);
        note(summary);
        if(current==Mode::Fixed) {
            out.changed|=check("Match GW2 zoom",s.fullZoom,nullptr);
            note("Scroll out as far as GW2 allows. Turn this off for a closer view with less pop-in on head turns.");
        }
    }
}

void VrMenu::hudPage(Settings& s,const MenuView& v,MenuWish& out) {
    const auto current=validMode(v.running<0?s.mode:unsigned(v.running));
    const bool theater=theaterMode(current);
    auto& depth=s.depthLayout;
    auto& shown=theater?s.hud:s.gameHud;
    auto& labels=theater?depth.worldLabels:s.worldLabels;
    section(theater?"Depth Mode theater":hybridMode(current)?"True Depth HUD":"True VR HUD",true);
    out.changed|=check("Show the game HUD",shown,"Skills, map, chat and game windows.");
    // Different IDs prevent a held drag from editing the other layout
    // if the mode hotkey is used while a slider is active.
    ImGui::PushID(theater?"Depth":"TrueVR");
    if(theater) {
        out.changed|=check("Match room to the scene",depth.room,
            "The floor and sky slowly pick up colors from the bottom and top of the game, without the HUD.");
        if(v.busy && v.state.projected && !v.state.passthrough)
            note("This headset session does not offer room view.");
        else if(s.worldCursor && s.cursor)
            note("Move the ray past the lower left edge and click the eye to see your room. Click again to return. A red slash means room view is off.");
        else
            note("Enable the 3D pointer to reach the room-view button below the screen.");
    }
    if(!theater) {
        using Ratio=ClientAspect;
        out.changed|=pick("Aspect ratio",s.hudAspect,Ratio::labels,int(Ratio::count),
            "GW2 arranges the original HUD for the new shape. Black borders fill unused monitor space. Match game restores your usual window.");
        if(s.hudAspect) {
            if(v.aspectState==Ratio::State::Applied)
                ImGui::TextDisabled("GW2 is drawing at %u x %u",v.clientWidth,v.clientHeight);
            else if(v.aspectState==Ratio::State::Refused)
                note("GW2 declined the resize. Choose Window in GW2, select Match game, then try the ratio again.");
            else if(v.aspectState==Ratio::State::Waiting)
                note("Waiting for GW2 to resize...");
            else
                note("In GW2, choose Graphics > Resolution > Window. True VR fills the screen and adds black borders.");
            if(s.hudAspect==Ratio::square)
                note(v.clientHeight && v.clientHeight<=1080 ?
                    "At 1080p GW2 can squeeze the minimap. Try 4:3 for more space." :
                    "1:1 adds two pixels to the width so GW2 keeps drawing the world.");
            note("Narrower layouts bring chat and the minimap in. More objects may pop in at the sides. Eye resolution stays the same.");
        }
    }
    if(theater || shown) {
        auto& size=theater?depth.size:s.hudSize;
        auto& forward=theater?depth.forward:s.hudForward;
        auto& curve=theater?depth.curve:s.hudCurve;
        auto& lift=theater?depth.lift:s.hudLift;
        auto& bulge=theater?depth.bulge:s.hudBulge;
        out.changed|=slide("Size",size,HudPlacement::minSize,HudPlacement::maxSize,"%.0f%%",
            theater?"Resizes the game and HUD together. At 100% the flat screen fits both eyes.":nullptr);
        if(theater)
            out.changed|=slide("Tilt",depth.down,-Settings::DepthLayout::limit,Settings::DepthLayout::limit,"%+.1f deg",
                "Rotate the theater around your seat. Negative angles tilt up and positive angles tilt down.");
        else out.changed|=slide("Tilt",s.skillDrop,HudPlacement::minDrop,HudPlacement::maxDrop,"%.1f deg down",
            "Rotate the HUD around your seat. Higher angles put the skill bar farther down. This was called Height.");
        out.changed|=slide("Height",lift,-HudPlacement::liftLimit,HudPlacement::liftLimit,"%+.2f m",
            "Move straight up or down without changing tilt or distance along the floor. Positive is up.");
        out.changed|=slide("Forward / back",forward,HudPlacement::nearest,HudPlacement::farthest,"%+.2f m",
            "Positive moves away along the floor. At steep angles the screen stops short of your seat so the skill bar stays in front.");
        out.changed|=slide("HUD curvature",curve,0.f,100.f,"%.0f%%",
            theater?"Curves the screen and HUD together. At 0% the theater is flat.":"0% is a flat HUD.");
        out.changed|=slide("Bulge",bulge,0.f,100.f,"%.0f%%",
            "Bow the top up and the bottom down at the center. Both sides stay put. Higher values stretch the artwork more.");
        if(ImGui::SmallButton("Reset HUD position")) {
            size=100.f;
            forward=lift=bulge=0;
            curve=theater?0.f:HudPlacement::defaultCurve;
            if(theater)depth.down=0;
            else {s.skillDrop=HudPlacement::defaultDrop;s.hudAspect=0;}
            out.changed=true;
        }
    }
    out.changed|=check("Names and damage numbers in 3D",labels,
        theater?"Places them at the character's depth. Also lifts game popups above the HUD. Off keeps the original flat interface.":
                "Places them at the character's depth.");
    if(labels) out.changed|=slide("Name size",theater?depth.nameSize:s.nameSize,75.f,200.f,"%.0f%%",nullptr);
    ImGui::PopID();
    section("Extras");
    out.changed|=check("Say when the game is not in front",s.focusNotice,
        "Shows a message in the headset when another window has the keyboard and the game stops listening.");
    out.changed|=check("Show the VR notice on the monitor",s.flatNotice,
        "A card in the middle of the monitor with a button to exit VR. The headset never shows it.");
    section("Desktop windows");
    if(!v.pro.windowsAllowed()) {
        if(v.pro.activation==pro::Activation::Checking)note("Checking your Pro Forever license...");
        else note("Alt+Tab multitasking in VR is part of Pro Forever. See Update / Pro Mode. Windows shortcuts still work as usual.");
    } else out.changed|=check("Windows in VR",s.panes,
        "Place and use desktop windows beside the game, even on the map, at character select and during loading.");
    if(s.panes && v.pro.windowsAllowed()) {
        const auto& key=s.keys[size_t(KeyAction::Windows)];
        const bool available=v.busy && !v.stopping && !s.demo;
        if(v.state.panes.failed) note((std::string("Off until VR starts again. ")+(v.state.panes.reason?v.state.panes.reason:"")).c_str(),amber);
        else if(!s.worldCursor) note("This needs the 3D pointer, see Mouse.",amber);
        else if(!available) note(key?("In VR, press "+Hotkeys::name(key)+" to see them.").c_str():"Set a key for them under Keys.");
        else {
            if(ImGui::Button("Show my windows"))out.windows=true;
            tip("Closes this menu and shows them in a row in front of you.");
            ImGui::SameLine();
            ImGui::TextColored(soft,"%s",key?Hotkeys::name(key).c_str():"");
        }
        out.changed|=check("Alt+Tab opens my windows in VR",s.paneAltTab,
            "Ctrl+Alt+Tab still opens the one of Windows.");
        out.changed|=check("Click and type in my windows",s.paneInput,
            "Click inside a window to use it. Then your keyboard and mouse belong to it, and the game does not hear them. "
            "Click outside the windows or press Alt+Tab to go back to the game.");
        if(s.paneAltTab && available && !v.state.panes.failed) {
            if(v.altTab==pane::AltTab::GameReads)
                note(("Guild Wars 2 reads the keyboard itself, so Alt+Tab stays with Windows."+
                      (key?" Use "+Hotkeys::name(key)+".":std::string{})).c_str(),amber);
            else if(v.altTab==pane::AltTab::Refused)
                note("Windows does not allow it right now. Alt+Tab stays with Windows.",amber);
        }
    }
    section("Keyboard camera");
    out.changed|=check("Show my keyboard (experimental)",s.keyboard,
        "Opens a window below the skill bar to the headset's own cameras. Recenter while facing your desk.");
    note("Passthrough opens a window onto your real keyboard. You can move the opening, but the keyboard stays where it is on your desk.");
    if(s.keyboard && v.busy && v.state.projected && !v.state.passthrough)
        note("The headset does not offer its cameras to games right now. On Steam Frame this needs SteamOS 0.5.8 and a matching SteamVR, both from the beta channel.");
    else if(s.keyboard) {
        auto& k=s.keyboardPlace;
        const auto& laid=v.state.keys;
        if(v.busy) {
            if(ImGui::Button("Find it with my controllers")) {++s.keyboardLay;out.changed=true;}
            tip("Lay both controllers on the keyboard, one at each end, and leave them there for two seconds. The opening moves there and takes its width.");
            if(laid.asking) {
                if(!laid.pair)note("Lay both controllers on the keyboard, one at each end. The headset does not see both yet. Press a button on them to wake them.",amber);
                else if(laid.rest>0)note("Hold still...");
                else note("Both controllers seen. Lay them on the keyboard, one at each end.");
            } else if(laid.laid)note("Found. Take the controllers away. The sliders still work.");
        }
        out.changed|=check("Follow my typing hands",s.keyboardAuto,
            "Only for headsets that see bare hands. Steam Frame does not report them to games yet. Nothing you type is kept or logged.");
        if(!s.keyboardAuto) {
            out.changed|=slide("Distance",k.forward,.1f,1.f,"%.2f m in front",nullptr);
            out.changed|=slide("Below eyes",k.down,.15f,1.f,"%.2f m",nullptr);
            out.changed|=slide("Sideways",k.right,-.6f,.6f,"%.2f m",nullptr);
            float turn=k.turn*57.29578f;
            if(slide("Turn",turn,-45.f,45.f,"%+.0f deg","For a keyboard at an angle. Plus moves its right end away from you.")) {
                k.turn=turn/57.29578f;
                out.changed=true;
            }
        } else if(v.busy) {
            using State=KeyFinder::Report::State;
            const auto state=v.state.keys.state;
            if(state==State::Found) note("Found.");
            else if(state==State::NoHands) note("The headset does not report bare hands. Use the button above.",amber);
            else note("Looking. Press a few keys.");
        }
        out.changed|=slide("Width",k.width,.25f,1.2f,"%.2f m",nullptr);
        float deep=k.deep();
        if(slide("Depth",deep,.1f,.6f,"%.2f m","How far the window reaches from front to back.")) {
            k.depth=deep;
            out.changed=true;
        }
        if(!s.keyboardAuto && ImGui::SmallButton("Reset keyboard window")) {k={};out.changed=true;}
    }
    section("VR icon");
    const auto& key=s.keys[size_t(KeyAction::Menu)];
    out.changed|=check("Show the icon",s.showIcon,"Click it to open this menu. Right-click it for more.");
    if(!s.showIcon) note(key ? ("Open this menu with "+Hotkeys::name(key)+".").c_str() :
                               "Set a key for this menu under Keys, or you cannot open it again.",key?soft:amber);
    else {
        constexpr const char* places[]{"Below the game's icons","After the game's icons","Where I put it"};
        const auto before=s.iconPlace;
        if(pick("Place",s.iconPlace,places,3,"Hold Shift and drag the icon to put it anywhere.")) {
            // Start a free place where the icon is now.
            if(s.iconPlace==2 && !s.iconX && !s.iconY) {s.iconX=before==1?30.f*s.iconSlots:0;s.iconY=before==1?0:30.f;}
            out.changed=true;
        }
        if(s.iconPlace==1) {
            int slots=int(s.iconSlots);
            field("Icons before it","How many icons the game shows at the top left.");
            if(ImGui::SliderInt("##slots",&slots,1,30,"%d",clampSlider)) {s.iconSlots=unsigned(slots);out.changed=true;}
        }
    }
}

void VrMenu::mouse(Settings& s,const MenuView& v,MenuWish& out) {
    section("Pointer",true);
    out.changed|=check("3D pointer with golden beam",s.worldCursor,
        "The ring at the end of the beam shows where you click. A silver edge means that the distance is uncertain.");
    out.changed|=check("Aim with VR controllers",s.controllerRay,"Turn this off to use only your mouse.");
    if(s.controllerRay) {
        if(!s.worldCursor)note("Turn on the 3D pointer above to aim with controllers.",amber);
        else if(v.controllerHand && !v.handClick)
            note("Controller aiming is active. No trigger binding is available. Use the mouse to click.",amber);
        else if(v.controllerHand)
            note(v.controllerHand==1 ? "Left controller aiming. Trigger clicks. Move the mouse to take over." :
                                       "Right controller aiming. Trigger clicks. Move the mouse to take over.",mint);
        else note("Point either controller to move the gold ray. Pull the trigger to click. Move the mouse to take it back.");
    }
    if(s.worldCursor) out.changed|=slide("Pointer speed",s.cursorSpeed,50.f,300.f,"%.0f%%","Fast strokes reach further. Slow aim stays precise at any value.");
    section("Turning");
    out.changed|=check("Look around freely while strafing",s.arrowTurn,
        "Your head looks, and right-drag turns your character. In GW2, set Turn Left and Turn Right to the arrow keys, and A and D to Strafe.");
    if(s.arrowTurn) out.changed|=slide("Turning speed",s.turnSensitivity,25.f,200.f,"%.0f%%","How far a mouse stroke turns your character. Your head is not affected.");
    section("Clicks and skills");
    out.changed|=check("Hold the camera while a right-click menu is open",s.menuGuard,
        "In True VR Mode, turn on the game HUD and the 3D pointer. You can look around while the game camera waits. Drag to steer again.");
    constexpr const char* leads[]{"Automatic","A little","More","Off"};
    out.changed|=pick("Ground skill aim",s.aimLead,leads,4,"Aims where the game camera will be when the skill starts. Try More if ground skills land behind the ring while you move or turn.");
    out.changed|=check("Settle the camera before a skill",s.aimSettle,"Try this if ground skills miss while you stand still. The skill starts a moment later.");
    out.changed|=check("Wait for my click after a skill key",s.aimHold,
        "For GW2's Normal ground targeting, where the key shows a ring and a click places it. The game camera rests for up to three seconds after any letter or number key except W A S D Q E F V, so the edge of your view fills in later.");
}

void VrMenu::keys(Settings& s,Hotkeys& hot,MenuWish& out,bool allowWindows) {
    const float em=ImGui::GetFontSize();
    note("Click a key, then press the new one. Middle and side mouse buttons work too.");
    ImGui::Spacing();
    const auto now=GetTickCount64();
    // The key of a feature that is off neither shows nor stands in the way.
    const int rows=int(Hotkeys::count)-(s.panes && allowWindows?0:1);
    static_assert(size_t(KeyAction::Windows)+1==Hotkeys::count);
    const auto put=[&](int action,const KeyChord& key) {
        s.keys[size_t(action)]=key;
        out.changed=true;
        keyNote_=nullptr;
        clash_=-1;
    };
    if(waiting_>=0) {
        KeyChord got;
        if(hot.answer(got)) {
            const int action=waiting_;
            waiting_=-1;
            if(got) {
                keyNote_=Hotkeys::refused(got,s.arrowTurn);
                if(!keyNote_) {
                    int other=-1;
                    for(int i=0;i<rows;++i) if(i!=action && s.keys[size_t(i)]==got) other=i;
                    if(other<0) put(action,got);
                    else {clash_=action;clashKey_=got;}
                }
            }
        } else if(now>=waitUntil_ || !hot.listening()) {hot.ignore();waiting_=-1;}
    }
    const Settings defaults;
    for(int i=0;i<rows;++i) {
        auto& key=s.keys[size_t(i)];
        ImGui::PushID(i);
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(Hotkeys::title(KeyAction(i)));
        tip(Hotkeys::hint(KeyAction(i)));
        ImGui::SameLine(em*10.f);
        const bool listens=waiting_==i;
        const auto label=(listens ? std::string("Press a key...") : Hotkeys::name(key))+"##key";
        ImGui::PushStyleColor(ImGuiCol_Text,listens ? amber : key ? ink : soft);
        const auto& style=ImGui::GetStyle();
        const float buttons=ImGui::CalcTextSize("Clear").x+ImGui::CalcTextSize("Default").x+
                            4*style.FramePadding.x+2*style.ItemSpacing.x+2;
        const float space=std::clamp(ImGui::GetContentRegionAvail().x-buttons,em*4.f,em*10.5f);
        if(wide(label.c_str(),listens,{space,0})) {
            if(listens) {hot.ignore();waiting_=-1;}
            else {hot.listen();waiting_=i;waitUntil_=now+8000;clash_=-1;keyNote_=nullptr;}
        }
        ImGui::PopStyleColor();
        if(!listens) tip("Click, then press the new key. Esc cancels.");
        ImGui::SameLine();
        if(ImGui::Button("Clear") && key) {put(i,{});}
        ImGui::SameLine();
        if(ImGui::Button("Default") && key!=defaults.keys[size_t(i)]) {
            const auto wanted=defaults.keys[size_t(i)];
            int other=-1;
            for(int n=0;n<rows;++n) if(n!=i && wanted && s.keys[size_t(n)]==wanted) other=n;
            if(other<0) put(i,wanted);
            else {clash_=i;clashKey_=wanted;keyNote_=nullptr;}
        }
        if(key && !(key.mods&(KeyChord::ctrl|KeyChord::alt)) && !(key.code&KeyChord::mouse))
            note("GW2 may use this key too. It will not reach the game.");
        ImGui::PopID();
    }
    if(clash_>=0) {
        int other=-1;
        for(int i=0;i<rows;++i) if(i!=clash_ && s.keys[size_t(i)]==clashKey_) other=i;
        if(other<0) clash_=-1;
        else {
            note((Hotkeys::name(clashKey_)+" already belongs to \""+Hotkeys::title(KeyAction(other))+"\".").c_str(),amber);
            const int action=clash_;
            if(ImGui::Button("Use it here")) {s.keys[size_t(other)]={};put(action,clashKey_);}
            ImGui::SameLine();
            if(ImGui::Button("Cancel")) clash_=-1;
        }
    }
    if(keyNote_) note(keyNote_,amber);
    ImGui::Spacing();
    if(ImGui::Button("Reset all keys")) {s.keys=defaults.keys;out.changed=true;clash_=-1;keyNote_=nullptr;}
}

void VrMenu::advanced(Settings& s,const MenuView& v,MenuWish& out) {
    const auto group=[](const char* name,bool open=false) {
        return ImGui::CollapsingHeader(name,open?ImGuiTreeNodeFlags_DefaultOpen:0);
    };
    if(v.trueVr) {
        const bool regular=s.recommended();
        if(regular)note("Recommended settings are active.",mint);
        else {
            if(ImGui::Button("Use recommended settings",{-1,0})) {
                s.recommended(true);
                out.changed=true;
            }
            note("Sets only the options on this tab. Keeps your resolution, camera, interface and controls.");
        }
        if(group("True VR performance",true)) {
            sceneryOptions(s,v,out);
            ImGui::Spacing();
            const unsigned enabled=unsigned(s.headThread)+unsigned(s.smoothMotion)+unsigned(s.sceneSlots)+unsigned(s.keepScenery);
            if(ImGui::TreeNodeEx("Other experiments",ImGuiTreeNodeFlags_SpanAvailWidth,"Other experiments (%u on)",enabled)) {
                otherExperiments(s,v,out);
                ImGui::TreePop();
            }
            if((enabled || !original.selected(s)) && ImGui::Button("Turn off all performance experiments")) {
                original.apply(s);
                s.headThread=s.sceneSlots=s.keepScenery=s.smoothMotion=false;
                out.changed=true;
            }
        }
        if(v.busy && !v.state.head.failed && v.state.head.active!=s.headThread)
            note(s.headThread ? "Stop and start VR to turn on Smooth head motion." :
                               "Stop and start VR to turn off Smooth head motion.",amber);
    }
    if(v.trueVr && group("Picture details")) {
        constexpr const char* capacities[]{"512 MiB","768 MiB (recommended)","1,024 MiB"};
        unsigned choice=s.sceneryMiB==1024?2u:s.sceneryMiB==768?1u:0u;
        if(pick("Scenery limit",choice,capacities,3,"Covers the current scene and saved angles. A higher limit may help when turning quickly. More visible scenery can take longer to draw.")) {
            s.sceneryMiB=512+256*choice;
            out.changed=true;
        }
        if(renderingGeometry(v.running)) {
            const unsigned active=scenery::SceneryBudget::effective(s.sceneryMiB,v.scenerySupply);
            if(active<s.sceneryMiB)
                ImGui::TextWrapped("Using %u MiB until more memory is available.",active);
            else ImGui::TextDisabled("Active limit %u MiB",active);
        }
        note("768 MiB (recommended). More room can fill gaps on a turn. Drawing more scenery can also cost time.");
        constexpr const char* details[]{"Low","Adaptive (recommended)","High"};
        out.changed|=pick("Texture detail",s.detail,details,3,"High copies more texture layers. Low trades fine surface detail for less copying.");
        note("Adaptive (recommended). Prioritize the main textures and reduce extra detail when copies take too much memory.");
        out.changed|=check("Transparent surfaces and effects",s.effects,nullptr);
        note("On (recommended). Keep water, glass and magic visible.");
        out.changed|=check("Smooth edges",s.smoothEdges,"Softens jagged edges of the world, like the game's own anti-aliasing.");
        note("On (recommended). Soften jagged edges at a small rendering cost.");
    }
    if(group("Flat game screen")) {
        const auto& key=s.keys[size_t(KeyAction::FullScreen)];
        note(key ? ("Press "+Hotkeys::name(key)+" in VR to see the whole game picture on a screen.").c_str() :
                   "Set a key under Keys to see the whole game picture on a screen in VR.");
        note("The recommended screen is 2.80 m wide, 2.00 m away and 0.10 m below eye level.");
        out.changed|=slide("Screen width",s.width,1.2f,5.f,"%.2f m",nullptr);
        out.changed|=slide("Screen distance",s.distance,1.f,4.f,"%.2f m",nullptr);
        out.changed|=slide("Screen height",s.height,-1.f,1.f,"%+.2f m","0 is at eye level.");
        out.changed|=check("Mark the mouse on the screen",s.cursor,nullptr);
        note("On (recommended). Keep the pointer visible on flat screens.");
    }
#ifdef GW2VR_PLAYER_RELEASE
    // Player-facing recovery is available without any reporting tools.
    if(v.trueVr && group("Rendering")) {
        out.changed|=check("Share data on the graphics card",s.shareGpu,"Faster. Turn it off if your driver has trouble with VR.");
        note("On (recommended). Avoid copying through the CPU. Turn off only to troubleshoot driver problems.");
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha,v.canRebuild?1.f:.45f);
        if(ImGui::Button("Rebuild the view") && v.canRebuild) out.rebuild=true;
        ImGui::PopStyleVar();
        tip("Drops the saved scenery and starts True VR again. Takes a few seconds.");
    }
#else
    if(group("Help with problems")) {
        if(v.trueVr) {
            const float w=(ImGui::GetContentRegionAvail().x-ImGui::GetStyle().ItemSpacing.x)*.5f;
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha,v.canRebuild?1.f:.45f);
            if(ImGui::Button("Rebuild the view",{w,0}) && v.canRebuild) out.rebuild=true;
            ImGui::PopStyleVar();
            tip("Drops the saved scenery and starts True VR again. Takes a few seconds.");
            ImGui::SameLine();
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha,v.canLearn && !v.learning?1.f:.45f);
            if(ImGui::Button(v.learning?"Learning...":"Learn missing scenery",{-1,0}) && v.canLearn && !v.learning) out.learn=true;
            ImGui::PopStyleVar();
            tip("Stand still and look at the missing building. The view may pause for a few seconds.");
            out.changed|=check("Share data on the graphics card",s.shareGpu,"Faster. Turn it off if your driver has trouble with VR.");
            note("On (recommended). Avoid copying through the CPU.");
        }
        ImGui::Text("World data: %s",v.served ? "available" : "missing");
        if(!v.state.headset.empty()) ImGui::TextWrapped("Headset: %s",v.state.headset.c_str());
        if(v.busy) {
            ImGui::TextDisabled("Game pictures %llu, skipped %llu",static_cast<unsigned long long>(v.copied),static_cast<unsigned long long>(v.skipped));
            ImGui::TextDisabled("Sent to the headset %llu",static_cast<unsigned long long>(v.state.presented));
        }
        if(v.state.projected) ImGui::TextDisabled("Game camera %.0f x %.0f degrees",v.state.horizontalFov,v.state.verticalFov);
        if(s.horizontal && v.drift>=0) ImGui::TextDisabled("Tilt during the last mouse turn: %.2f degrees",v.drift);
        ImGui::TextDisabled("Reports for the developer");
        if(v.trueVr) {
            if(ImGui::Button(v.probing?"Cancel the background test":"Test the background camera")) out.probe=true;
            tip("Finds out whether the view can still turn while another program is in front. Run the game in a window and stand somewhere safe. "
                "Press this, click another program within two minutes, then leave the mouse alone for 15 seconds.");
            if(v.probe && *v.probe) note(v.probe);
        }
        if(v.watching) ImGui::TextUnformatted("Watching. Turn the camera with the mouse.");
        else if(ImGui::Button("Watch the camera for 15 seconds")) out.watch=true;
        if(v.cameraReport && *v.cameraReport) {
            ImGui::SameLine();
            if(ImGui::Button("Copy##camera")) ImGui::SetClipboardText(v.cameraReport);
        }
        if(v.surveying) ImGui::TextUnformatted("Waiting for a game picture...");
        else if(ImGui::Button("Examine one game picture")) out.survey=true;
        if(!v.surveying && v.frameReport && *v.frameReport) {
            ImGui::SameLine();
            if(ImGui::Button("Copy##frame")) ImGui::SetClipboardText(v.frameReport);
        }
    }
#endif
    ImGui::Spacing();
    if(ImGui::Button("Restore defaults")) {
        s=restored(s);
        resolution_.cancel();
        out.restore=out.changed=true;
    }
    tip("Resets every option except your keys, the icon and how VR starts.");
}

namespace {
// A headset from the front, in the cream tone of the game's own icons. All
// lengths follow the size, so it stays sharp at every interface size.
void glyph(ImDrawList& d,ImVec2 c,float side,ImU32 fill,ImU32 edge) {
    const float u=side/38.f;
    const auto shape=[&](float grow,ImU32 color) {
        const float g=grow*u;
        // Strap over the head, then the visor with a notch for the nose.
        d.PathClear();
        d.PathArcTo({c.x,c.y+2.f*u},10.6f*u,3.14159f*1.13f,3.14159f*1.87f,20);
        d.PathStroke(color,false,2.f*u+2*g);
        const float l=c.x-12.f*u-g,r=c.x+12.f*u+g,t=c.y-4.5f*u-g,m=c.y+3.f*u,b=c.y+8.5f*u+g,round=3.4f*u+g;
        d.AddRectFilled({l,t},{r,m},color,round,ImDrawCornerFlags_Top);
        for(const float side:{-1.f,1.f}) {
            const float out=c.x+side*(12.f*u+g);
            d.PathClear();
            d.PathLineTo({c.x,m-.5f*u});
            d.PathLineTo({c.x+side*(1.6f*u-g*.5f),m+.4f*u});
            d.PathLineTo({c.x+side*(4.4f*u-g),b});
            d.PathLineTo({out-side*round,b});
            d.PathArcTo({out-side*round,b-round},round,3.14159f*.5f,side>0?0.f:3.14159f,8);
            d.PathLineTo({out,m-.5f*u});
            d.PathFillConvex(color);
        }
    };
    shape(1.1f,edge);
    shape(0,fill);
    // A dark band across the front keeps it apart from a plain mask.
    d.AddRectFilled({c.x-8.6f*u,c.y-1.4f*u},{c.x+8.6f*u,c.y+1.2f*u},edge,1.3f*u);
}
}

void VrMenu::icon(const IconRect& at,float scale,bool open,Settings& s,const MenuView& v,MenuWish& out) {
    const Look look;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(0,0));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize,ImVec2(1,1));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,0.f);
    ImGui::SetNextWindowPos({at.x,at.y});
    ImGui::SetNextWindowSize({at.w,at.h});
    const bool visible=ImGui::Begin("##GW2VRIcon",nullptr,quiet|ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar(3);
    if(visible) {
        const bool clicked=ImGui::InvisibleButton("##icon",{at.w,at.h});
        const bool hover=ImGui::IsItemHovered(),active=ImGui::IsItemActive();
        if(ImGui::IsItemActivated()) dragged_=false;
        const auto moved=ImGui::GetIO().MouseDelta;
        if(active && ImGui::GetIO().KeyShift && (dragged_ || ImGui::IsMouseDragging(0))) {
            // From now on the player owns the place.
            const float to=std::max(scale,.01f);
            if(!dragged_) {s.iconPlace=2;s.iconX=at.x/to;s.iconY=at.y/to;}
            dragged_=true;
            s.iconX+=moved.x/to;s.iconY+=moved.y/to;
            out.changed=true;
        } else if(clicked && !dragged_) out.toggle=true;
        auto& d=*ImGui::GetWindowDrawList();
        const ImVec2 c{at.x+at.w*.5f,at.y+at.h*.5f};
        const float side=std::min(at.w,at.h);
        const ImU32 cream=hover || open ? IM_COL32(250,244,214,255) : IM_COL32(190,186,158,245);
        glyph(d,c,side,cream,IM_COL32(18,20,20,235));
        const bool warn=v.tone==MenuView::Tone::Warn;
        if(v.busy || warn) {
            const ImVec2 dot{at.x+side*.80f,at.y+side*.24f};
            d.AddCircleFilled(dot,side*.105f,IM_COL32(12,16,18,255),16);
            d.AddCircleFilled(dot,side*.075f,warn ? IM_COL32(255,181,99,255) : IM_COL32(102,225,199,255),16);
        }
        if(hover && !active) {
            ImGui::BeginTooltip();
            const auto& key=s.keys[size_t(KeyAction::Menu)];
            brand::row(v.pro,ImGui::GetIO().DisplaySize.x*.66f);
            if(key) {ImGui::SameLine();ImGui::TextDisabled("  %s",Hotkeys::name(key).c_str());}
            ImGui::TextDisabled("%s",v.busy||warn ? v.title.c_str() : "Click to open. Right-click for more.");
            ImGui::EndTooltip();
        }
        if(ImGui::BeginPopupContextItem("##more")) {
            brand::row(v.pro,ImGui::GetFontSize()*13.f);
            ImGui::Separator();
            if(ImGui::MenuItem(v.busy?"Stop VR":"Start VR")) (v.busy?out.stop:out.start)=true;
            if(!v.busy && v.trueVr) ImGui::TextDisabled("%s",modeName(Mode(s.mode)));
            if(v.busy && ImGui::MenuItem("Recenter")) out.recenter=true;
            if(ImGui::MenuItem("Performance display",nullptr,s.performance)) {
                s.performance=!s.performance;
                out.changed=true;
            }
            ImGui::Separator();
            if(ImGui::MenuItem(open?"Close the menu":"Settings")) out.toggle=true;
            ImGui::EndPopup();
        }
    }
    ImGui::End();
}

VrMenu::Bar VrMenu::sharedBar(IconRect& at) {
    const auto* w=ImGui::FindWindowByName("QuickAccess");
    if(!w) return Bar::Unknown;
    // It may draw before or after us in the same frame.
    if(w->LastFrameActive<ImGui::GetFrameCount()-2 || w->Size.x<=0 || w->Size.y<=0) return Bar::Hidden;
    at={w->Pos.x,w->Pos.y,w->Size.x,w->Size.y};
    return Bar::Shown;
}

bool VrMenu::over(float l,float t,float r,float b) {
    const auto* w=ImGui::FindWindowByName("GW2 VR");
    return w && w->Active && w->Pos.x<r && w->Pos.x+w->Size.x>l && w->Pos.y<b && w->Pos.y+w->Size.y>t;
}

void VrMenu::boxes(pane::Menus& out) noexcept {
    out.count=0;
    const auto* g=ImGui::GetCurrentContext();
    const auto size=g?g->IO.DisplaySize:ImVec2{};
    if(!(size.x>0 && size.y>0)) return;
    for(int i=g->Windows.Size;i-- && out.count<pane::maxMenus;) { // the front one first
        const auto* w=g->Windows[i];
        if(!w->Active || w->Hidden || w->SkipItems || w->ParentWindow || (w->Flags&ImGuiWindowFlags_NoMouseInputs)) continue;
        const pane::Box box{std::max(0.f,w->Pos.x/size.x),std::max(0.f,w->Pos.y/size.y),
                            std::min(1.f,(w->Pos.x+w->Size.x)/size.x),std::min(1.f,(w->Pos.y+w->Size.y)/size.y)};
        if(box.u1>box.u0 && box.v1>box.v0) out.boxes[out.count++]=box;
    }
}

void VrMenu::quick(const IconRect& at,const Settings& s,const MenuView& v,MenuWish& out) {
    // Closing it hides it until the next world, but never a countdown.
    if(quickClosed_ && v.countdown<=0) return;
    const Look look;
    const float em=ImGui::GetFontSize();
    const auto screen=ImGui::GetIO().DisplaySize;
    const float width=std::max(1.f,std::min(em*15.f,screen.x-8.f));
    const float left=std::clamp(at.x+4.f,4.f,std::max(4.f,screen.x-width-4.f));
    ImGui::SetNextWindowPos({left,at.bottom()+4.f});
    ImGui::SetNextWindowSizeConstraints({width,0},{width,em*20.f});
    ImGui::SetNextWindowBgAlpha(.88f);
    if(ImGui::Begin("##GW2VRQuick",nullptr,quiet|ImGuiWindowFlags_AlwaysAutoResize)) {
        // If the icon is near the bottom, open above it. Re-evaluate when
        // the countdown changes the height or the desktop shape changes.
        const auto height=ImGui::GetWindowHeight();
        if(at.bottom()+height+8.f>screen.y)
            ImGui::SetWindowPos({left,std::clamp(at.y-height-4.f,4.f,std::max(4.f,screen.y-height-4.f))});
        brand::row(v.pro,ImGui::GetContentRegionAvail().x);
        const float gap=ImGui::GetStyle().ItemSpacing.x,x=ImGui::GetFrameHeight();
        if(v.countdown>0) {
            ImGui::TextColored(mint,"Headset found");
            ImGui::Text("%s starts in %d",modeName(Mode(s.mode)),int(std::ceil(v.countdown)));
            if(ImGui::Button("Cancel",{-1,em*1.9f})) out.stop=true;
        } else {
            const float w=ImGui::GetContentRegionAvail().x-x-gap;
            if(!v.busy) {
                if(wide("Start VR",true,{w,em*2.1f})) out.start=true;
            } else if(stopButton(v.stopping,{w,em*2.1f})) out.stop=true;
            ImGui::SameLine();
            if(ImGui::Button("x",{x,em*2.1f})) quickClosed_=true;
            tip("Hide until you have been in a world.");
            if(v.busy) {
                if(recenterButton({-1,0})) out.recenter=true;
            } else if(v.trueVr) {
                const auto current=validMode(s.mode);
                bool orbit=orbits(current);
                ImGui::SetNextItemWidth(-1);
                if(ImGui::BeginCombo("##mode",primaryName(current))) {
                    for(const auto choice:primaryModes(current,s.orbitBeforeTrueDepth,s.trueDepthOrbit))
                        if(ImGui::Selectable(primaryName(choice),choice==current))out.prefer=int(choice);
                    ImGui::EndCombo();
                }
                if(check("Orbit",orbit,hybridMode(current)?"Saved separately for True Depth.":
                         "Orbit around your character as you turn your head."))
                    out.prefer=int(withOrbit(current,orbit));
            }
            if(v.tone==MenuView::Tone::Warn || v.busy) note(v.title.c_str(),v.tone==MenuView::Tone::Warn?amber:soft);
            if(ImGui::Button("Settings",{-1,0})) out.toggle=true;
        }
    }
    ImGui::End();
}

void VrMenu::monitor(const IconRect& at,const PerfView& p,Settings& s,MenuWish& out) {
    const Look look;
    const float em=ImGui::GetFontSize();
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding,ImVec2(std::round(em*.45f),std::round(em*.2f)));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing,ImVec2(std::round(em*.5f),1.f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowMinSize,ImVec2(1,1));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize,0.f);
    const auto& io=ImGui::GetIO();
    const bool movable=s.iconPlace==2;
    const bool placed=movable && s.monitorX>=0 && s.monitorY>=0;
    const auto pad=ImGui::GetStyle().WindowPadding;
    const float rows=s.isTrueDepth() || p.trueDepth ? 3.f:2.f;
    const ImVec2 size{std::ceil(em*19.f+2*pad.x),std::ceil(rows*ImGui::GetTextLineHeight()+rows-1+2*pad.y)};
    const float dx=std::max(0.f,io.DisplaySize.x-size.x),dy=std::max(0.f,io.DisplaySize.y-size.y);
    const float beside=at.right()+4.f<=dx ? at.right()+4.f : at.x-size.x-4.f;
    const ImVec2 pos{placed?dx*s.monitorX:std::clamp(beside,0.f,dx),placed?dy*s.monitorY:std::clamp(at.y,0.f,dy)};
    ImGui::SetNextWindowPos(pos);
    ImGui::SetNextWindowSize(size);
    ImGui::SetNextWindowBgAlpha(.62f);
    if(ImGui::Begin("##GW2VRMonitor",nullptr,quiet|(movable?0:ImGuiWindowFlags_NoInputs))) {
        if(movable) {
            const auto start=ImGui::GetCursorPos();
            ImGui::SetCursorPos({0,0});
            ImGui::InvisibleButton("##MoveNumbers",size,ImGuiButtonFlags_MouseButtonRight);
            if(ImGui::IsItemActivated()){
                monitorGrabX_=io.MousePos.x-pos.x;
                monitorGrabY_=io.MousePos.y-pos.y;
            }
            if(ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Right) && ImGui::IsMousePosValid()){
                s.monitorX=std::clamp((io.MousePos.x-monitorGrabX_)/std::max(dx,1.f),0.f,1.f);
                s.monitorY=std::clamp((io.MousePos.y-monitorGrabY_)/std::max(dy,1.f),0.f,1.f);
                out.changed=true;
            }
            ImGui::SetCursorPos(start);
        }
        // Fixed columns, so the window keeps its size while numbers change.
        const auto cell=[&](float x,const char* name,bool bad,const char* format,auto... values) {
            if(x>0) ImGui::SameLine(x);
            ImGui::TextColored(soft,"%s",name);
            ImGui::SameLine(x+em*3.3f);
            char text[48];
            std::snprintf(text,sizeof text,format,values...);
            ImGui::TextColored(bad?amber:ink,"%s",text);
        };
        const float second=em*8.6f;
        if(!p.valid) ImGui::TextColored(soft,"Measuring...");
        else {
            if(p.display>0) cell(0,"VR",p.slow,"%.0f / %.0f",p.headset,p.display);
            else cell(0,"VR",p.slow,"%.0f",p.headset);
            if(p.trueDepth)cell(second,"Center",false,"%.0f/s",p.centerHz);
            else if(p.trueVr)cell(second,"World",false,"%.0f/s  %u ms",p.updates,p.ageMs);
            cell(0,"Game",false,"%.0f",p.game);
            if(p.gpuMs>0 && p.budgetMs>0) cell(second,"GPU",p.gpuOver,"%.1f / %.1f ms",p.gpuMs,p.budgetMs);
            if(p.trueDepth)cell(0,"Sides",false,"%.0f/s  %u ms",p.updates,p.ageMs);
        }
        ImGui::SameLine(em*18.f);
        ImGui::Dummy({0,0});
    }
    ImGui::End();
    ImGui::PopStyleVar(4);
}
} // namespace vr
