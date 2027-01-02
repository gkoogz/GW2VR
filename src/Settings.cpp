#include "Settings.h"
#include "EyeResolution.h"
#include "HudPlacement.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <locale>
#include <variant>
#include <windows.h>

namespace vr {
namespace {
using Slot=std::variant<bool*,float*,unsigned*,KeyChord*>;
// The only list of stored names. Reading, writing and defaults follow it.
template<class Visit> void fields(Settings& s,Visit&& at) {
    at("mode",&s.mode); at("autoStart",&s.autoStart); at("quickMenu",&s.quickMenu);
    at("orbitBeforeTrueDepth",&s.orbitBeforeTrueDepth);
    at("trueDepth.orbit",&s.trueDepthOrbit);
    at("trueDepth.orbitSensitivity",&s.trueDepthOrbitSensitivity);
    at("showIcon",&s.showIcon); at("iconPlace",&s.iconPlace); at("iconSlots",&s.iconSlots);
    at("iconX",&s.iconX); at("iconY",&s.iconY); at("interfaceScale",&s.interfaceScale);
    at("performance",&s.performance); at("focusNotice",&s.focusNotice); at("flatNotice",&s.flatNotice);
    at("monitor.x",&s.monitorX); at("monitor.y",&s.monitorY);
    at("menuGuard",&s.menuGuard); at("aimLead",&s.aimLead); at("aimSettle",&s.aimSettle); at("aimHold",&s.aimHold);
    at("sceneryMiB",&s.sceneryMiB); at("sceneryLighting",&s.sceneryLighting);
    at("sceneryPace",&s.sceneryPace);
    at("headThread",&s.headThread); at("sceneSlots",&s.sceneSlots); at("keepScenery",&s.keepScenery); at("shareGpu",&s.shareGpu);
    at("key.menu",&s.keys[size_t(KeyAction::Menu)]);
    at("key.recenter",&s.keys[size_t(KeyAction::Recenter)]);
    at("key.startStop",&s.keys[size_t(KeyAction::StartStop)]);
    at("key.fullScreen",&s.keys[size_t(KeyAction::FullScreen)]);
    at("key.nextMode",&s.keys[size_t(KeyAction::NextMode)]);
    at("key.performance",&s.keys[size_t(KeyAction::Performance)]);
    at("key.windows",&s.keys[size_t(KeyAction::Windows)]);
    at("panes",&s.panes); at("paneAltTab",&s.paneAltTab); at("paneUse",&s.paneInput);
    at("immersive",&s.immersive); at("cameraOrigin",&s.cameraOrigin);
    at("fullZoom",&s.fullZoom);
    at("renderScale",&s.renderScale); at("eyePixels",&s.eyePixels);
    at("adaptiveWorld",&s.adaptiveWorld); at("dynamicLevel",&s.dynamicLevel); at("worldScale",&s.worldScale);
    at("detail",&s.detail); at("effects",&s.effects); at("smoothMotion",&s.smoothMotion); at("smoothEdges",&s.smoothEdges);
    at("gameHud",&s.gameHud); at("worldLabels",&s.worldLabels); at("hudSize",&s.hudSize);
    at("skillDrop",&s.skillDrop); at("hudCurve",&s.hudCurve); at("nameSize",&s.nameSize);
    at("hudForward",&s.hudForward);
    at("hudLift",&s.hudLift); at("hudBulge",&s.hudBulge); at("hudAspect",&s.hudAspect);
    at("stereoDepth",&s.stereoDepth); at("depth.stereoDepth",&s.depthLayout.stereoDepth);
    at("depth.size",&s.depthLayout.size); at("depth.down",&s.depthLayout.down);
    at("depth.lift",&s.depthLayout.lift); at("depth.bulge",&s.depthLayout.bulge);
    at("depth.forward",&s.depthLayout.forward); at("depth.curve",&s.depthLayout.curve);
    at("depth.nameSize",&s.depthLayout.nameSize); at("depth.worldLabels",&s.depthLayout.worldLabels);
    at("depth.room",&s.depthLayout.room);
    at("worldCursor",&s.worldCursor); at("cursorSpeed",&s.cursorSpeed);
    at("arrowTurn",&s.arrowTurn); at("turnSensitivity",&s.turnSensitivity);
    at("orbitSensitivity",&s.orbitSensitivity); at("depth.orbitSensitivity",&s.depthOrbitSensitivity);
    at("playerHeight",&s.playerHeight);at("playerPitch",&s.playerPitch);
    at("controllerRay",&s.controllerRay);
    at("horizontal",&s.horizontal);
    at("keyboard",&s.keyboard); at("keyboard.right",&s.keyboardPlace.right);
    at("keyboard.forward",&s.keyboardPlace.forward); at("keyboard.down",&s.keyboardPlace.down);
    at("keyboard.width",&s.keyboardPlace.width); at("keyboard.depth",&s.keyboardPlace.depth);
    at("keyboard.turn",&s.keyboardPlace.turn); at("keyboard.auto",&s.keyboardAuto);
    at("screen.width",&s.width); at("screen.distance",&s.distance); at("screen.height",&s.height);
    at("cursor",&s.cursor); at("hud",&s.hud); at("stereo",&s.stereo);
    at("strength",&s.strength); at("focus",&s.focus); at("surround",&s.surround);
    at("lockHeading",&s.lockHeading); at("desk",&s.desk); at("behind",&s.behind);
    at("above",&s.above); at("wheelZoom",&s.wheelZoom);
}
template<class T> bool number(const std::string& text,T& out) {
    T value{};
    const auto end=text.data()+text.size();
    const auto got=std::from_chars(text.data(),end,value);
    if(got.ec!=std::errc{} || got.ptr!=end) return false;
    out=value;
    return true;
}
bool assign(const Slot& slot,const std::string& text) {
    if(auto p=std::get_if<bool*>(&slot)) {
        if(text!="0" && text!="1") return false;
        **p=text=="1";
        return true;
    }
    if(auto p=std::get_if<float*>(&slot)) {
        float value{};
        if(!number(text,value) || !std::isfinite(value)) return false;
        **p=value;
        return true;
    }
    if(auto p=std::get_if<unsigned*>(&slot)) return number(text,**p);
    return KeyChord::parse(text,**std::get_if<KeyChord*>(&slot));
}
std::string shown(const Slot& slot) {
    if(auto p=std::get_if<bool*>(&slot)) return **p?"1":"0";
    if(auto p=std::get_if<unsigned*>(&slot)) return std::to_string(**p);
    if(auto p=std::get_if<KeyChord*>(&slot)) return (*p)->text();
    char text[48];
    const auto end=std::to_chars(text,text+sizeof text,**std::get_if<float*>(&slot));
    return {text,end.ptr};
}
std::string trimmed(std::string text) {
    const auto first=text.find_first_not_of(" \t\r");
    if(first==std::string::npos) return {};
    return text.substr(first,text.find_last_not_of(" \t\r")-first+1);
}
Settings keyed(std::istream& in) {
    Settings s;
    std::vector<std::pair<const char*,Slot>> known;
    fields(s,[&](const char* key,auto* at){known.emplace_back(key,Slot(at));});
    std::string line;
    while(std::getline(in,line)) {
        if(line.size()>512) continue;
        const auto split=line.find('=');
        if(split==std::string::npos) continue;
        const auto key=trimmed(line.substr(0,split)),value=trimmed(line.substr(split+1));
        const auto found=std::find_if(known.begin(),known.end(),[&](const auto& k){return key==k.first;});
        // A damaged value keeps the default of that one field.
        if(found!=known.end()) assign(found->second,value);
        else if(key=="menus" || key.rfind("seat.",0)==0) continue; // Retired settings.
        else if(!key.empty() && s.unknown.size()<256) s.unknown.emplace_back(key,value);
    }
    s.clamp();
    return s;
}
bool isKeyed(const std::filesystem::path& path) {
    std::ifstream in(path);
    std::string word;
    return in >> word && word=="gw2vr";
}
}

std::string KeyChord::text() const {
    if(!code) return "none";
    std::string out;
    if(mods&ctrl) out+="ctrl+";
    if(mods&alt) out+="alt+";
    if(mods&shift) out+="shift+";
    char key[16];
    if(code&mouse) std::snprintf(key,sizeof key,"mouse%u",unsigned(code&0xff));
    else std::snprintf(key,sizeof key,"%s%02x",code&extended?"ex":"sc",unsigned(code&0xff));
    return out+key;
}

bool KeyChord::parse(const std::string& text,KeyChord& out) {
    KeyChord c;
    if(text=="none") {out=c;return true;}
    size_t at=0;
    for(;;) {
        const auto plus=text.find('+',at);
        if(plus==std::string::npos) break;
        const auto word=text.substr(at,plus-at);
        if(word=="ctrl") c.mods|=ctrl;
        else if(word=="alt") c.mods|=alt;
        else if(word=="shift") c.mods|=shift;
        else return false;
        at=plus+1;
    }
    const auto key=text.substr(at);
    unsigned value{};
    const auto digits=[&](size_t skip,int base) {
        const auto end=key.data()+key.size();
        const auto got=std::from_chars(key.data()+skip,end,value,base);
        return key.size()>skip && got.ec==std::errc{} && got.ptr==end && value && value<=0xff;
    };
    if(key.rfind("mouse",0)==0) {
        if(!digits(5,10) || value<3 || value>5) return false; // Never left or right.
        c.code=uint16_t(mouse|value);
    } else if(key.rfind("sc",0)==0 || key.rfind("ex",0)==0) {
        if(!digits(2,16)) return false;
        c.code=uint16_t((key[0]=='e'?extended:0)|value);
    } else return false;
    out=c;
    return true;
}

void Settings::selectMode(Mode selected) noexcept {
    const auto next=validMode(unsigned(selected));
    // Repeated starts, including automatic starts after reloading the
    // profile, must keep the choice made before entering True Depth.
    if(hybridMode(next)) {
        if(!isTrueDepth())orbitBeforeTrueDepth=orbits(validMode(mode));
        trueDepthOrbit=orbits(next);
    }
    mode=unsigned(next);
    if(!theaterMode(next))cameraOrigin=orbits(next)?2u:0u;
}

void Settings::clamp() {
    const Settings defaults;
    auto safe = [](float value, float low, float high, float fallback) {
        return std::isfinite(value) ? std::clamp(value, low, high) : fallback;
    };
    width = safe(width, 1.2f, 5.f, defaults.width);
    distance = safe(distance, 1.f, 4.f, defaults.distance);
    height = safe(height, -1.f, 1.f, defaults.height);
    hudSize=safe(hudSize,HudPlacement::minSize,HudPlacement::maxSize,defaults.hudSize);
    skillDrop=safe(skillDrop,HudPlacement::minDrop,HudPlacement::maxDrop,defaults.skillDrop);
    hudCurve=safe(hudCurve,0.f,100.f,defaults.hudCurve);
    hudForward=safe(hudForward,HudPlacement::nearest,HudPlacement::farthest,0.f);
    hudLift=safe(hudLift,-HudPlacement::liftLimit,HudPlacement::liftLimit,0.f);
    hudBulge=safe(hudBulge,0.f,100.f,0.f);
    hudAspect=ClientAspect::valid(hudAspect);
    nameSize=safe(nameSize,75.f,200.f,defaults.nameSize);
    auto& theater=depthLayout;
    const auto& initial=defaults.depthLayout;
    theater.size=safe(theater.size,HudPlacement::minSize,HudPlacement::maxSize,initial.size);
    theater.down=safe(theater.down,-DepthLayout::limit,DepthLayout::limit,initial.down);
    theater.forward=safe(theater.forward,HudPlacement::nearest,HudPlacement::farthest,initial.forward);
    theater.curve=safe(theater.curve,0.f,100.f,initial.curve);
    theater.lift=safe(theater.lift,-HudPlacement::liftLimit,HudPlacement::liftLimit,initial.lift);
    theater.bulge=safe(theater.bulge,0.f,100.f,initial.bulge);
    theater.nameSize=safe(theater.nameSize,75.f,200.f,initial.nameSize);
    strength = safe(strength, 0.f, 1.f, defaults.strength);
    focus = safe(focus, 1.f, 20.f, defaults.focus);
    stereoDepth=WorldStereo::valid(stereoDepth);
    depthLayout.stereoDepth=WorldStereo::valid(depthLayout.stereoDepth);
    worldScale = safe(worldScale, .5f, 2.f, defaults.worldScale);
    renderScale = safe(renderScale, .42f, 2.f, defaults.renderScale);
    if(eyePixels<minCustomSide || eyePixels>maxEyeSide) eyePixels=0;
    if(detail>2) detail=defaults.detail;
    if(!dynamicLevel || dynamicLevel>3) dynamicLevel=defaults.dynamicLevel;
    // Value 1 used to mean a second form of fixed zoom. All old fixed
    // presets now use wheel control. Preserve the v3 fields for rollback.
    if(cameraOrigin!=2) cameraOrigin=defaults.cameraOrigin;
    mode=unsigned(validMode(mode));
    if(isTrueDepth())selectMode(Mode(mode));
    if(iconPlace>2) iconPlace=defaults.iconPlace;
    if(!iconSlots || iconSlots>30) iconSlots=defaults.iconSlots;
    iconX=safe(iconX,-8000.f,8000.f,0.f);
    iconY=safe(iconY,-8000.f,8000.f,0.f);
    interfaceScale=safe(interfaceScale,.5f,4.f,1.f);
    if(!(monitorX>=0 && monitorX<=1 && monitorY>=0 && monitorY<=1))monitorX=monitorY=-1.f;
    sceneryMiB=scenery::SceneryBudget::valid(sceneryMiB);
    if(sceneryLighting>2) sceneryLighting=0;
    if(sceneryPace>2) sceneryPace=0;
    if(aimLead>3) aimLead=defaults.aimLead;
    behind=safe(behind,1.f,16.f,defaults.behind);
    above=safe(above,1.f,10.f,defaults.above);
    cursorSpeed=safe(cursorSpeed,50.f,300.f,defaults.cursorSpeed);
    keyboardPlace.right=safe(keyboardPlace.right,-.6f,.6f,0.f);
    keyboardPlace.forward=safe(keyboardPlace.forward,.1f,1.f,.42f);
    keyboardPlace.down=safe(keyboardPlace.down,.15f,1.f,.42f);
    keyboardPlace.width=safe(keyboardPlace.width,.25f,1.2f,.56f);
    if(keyboardPlace.depth!=0) keyboardPlace.depth=safe(keyboardPlace.depth,.1f,.6f,0.f);
    keyboardPlace.turn=safe(keyboardPlace.turn,-.7854f,.7854f,0.f);
    turnSensitivity=safe(turnSensitivity,25.f,200.f,defaults.turnSensitivity);
    orbitSensitivity=safe(orbitSensitivity,25.f,200.f,100.f);
    depthOrbitSensitivity=safe(depthOrbitSensitivity,25.f,200.f,100.f);
    trueDepthOrbitSensitivity=safe(trueDepthOrbitSensitivity,25.f,200.f,100.f);
    playerHeight=safe(playerHeight,-5.f,5.f,0.f);
    playerPitch=safe(playerPitch,-30.f,30.f,0.f);
    // Newer than the other actions. A profile may already use its key.
    auto& windows=keys[size_t(KeyAction::Windows)];
    for(size_t i=0;i<keys.size();++i) if(i!=size_t(KeyAction::Windows) && keys[i]==windows) windows={};
}

bool Settings::stored(const std::filesystem::path& folder) {
    std::error_code ec;
    for(const auto name:{L"settings.ini",L"settings.ini.bak",L"settings.txt"})
        if(std::filesystem::exists(folder/name,ec)) return true;
    return false;
}

Settings Settings::load(const std::filesystem::path& folder,LegacyScreen legacy) {
    const auto file=folder/L"settings.ini",backup=folder/L"settings.ini.bak";
    if(isKeyed(file)) return read(file);
    if(isKeyed(backup)) return read(backup);
    return read(folder/L"settings.txt",legacy);
}

Settings Settings::read(const std::filesystem::path& path,LegacyScreen legacy) {
    if(isKeyed(path)) {
        std::ifstream in(path);
        std::string header;
        std::getline(in,header);
        return keyed(in);
    }
    Settings s;
    std::ifstream in(path);
    in.imbue(std::locale::classic());
    int version = 0;
    unsigned layoutRevision=0;
    if (!(in >> version) || (version < 1 || version > 3) ||
        !(in >> s.width >> s.distance >> s.height >> s.cursor >> s.stereo >> s.strength >> s.focus))
        return {};
    if (version >= 2 && !(in >> s.immersive >> s.worldScale >> s.renderScale >> s.hud)) return {};
    if (version == 3) {
        if(!(in >> s.lockHeading >> s.surround)) return {};
        s.horizontal=true; // Preserve the pre-v4 level-only camera when the key is absent.
        // Optional field keeps v3 readable by prior builds.
        bool desk;
        if(in >> desk) s.desk=desk;
        bool horizontal;
        unsigned detail;
        if(in >> horizontal >> detail) {s.horizontal=horizontal;s.detail=detail;}
        float back,rise;
        bool effects;
        if(in >> back >> rise >> effects) {
            s.behind=back;s.above=rise;s.effects=effects;
            unsigned origin;
            bool pointer;
            if(in >> origin >> pointer) {
                s.cameraOrigin=origin;s.worldCursor=pointer;
                bool arrows;
                if(in >> arrows) {
                    s.arrowTurn=arrows;
                    float sensitivity;
                    if(in >> sensitivity) {
                        s.turnSensitivity=sensitivity;
                        bool zoom;
                        if(in >> zoom) {
                            s.wheelZoom=zoom;
                            unsigned pixels;
                            if(in >> pixels) {
                                s.eyePixels=pixels;
                                bool panel,labels;
                                float size,drop;
                                if(in >> panel >> labels >> size >> drop) {
                                    s.gameHud=panel;s.worldLabels=labels;
                                    s.hudSize=size;s.skillDrop=drop;
                                    float curvature;
                                    if(in >> curvature){
                                        s.hudCurve=curvature;
                                        float names;
                                        if(in >> names) {
                                            s.nameSize=names;
                                            bool adaptive;
                                            if(in >> adaptive) {
                                                s.adaptiveWorld=adaptive;
                                                in >> layoutRevision;
                                                bool windows;
                                                if(in >> windows) {
                                                    // Read the obsolete switch to keep later fields aligned.
                                                    float pace;
                                                    if(in >> pace) {
                                                        s.cursorSpeed=pace;
                                                        bool keys;
                                                        DeskWindow::Place at;
                                                        if(in >> keys >> at.right >> at.forward >> at.down >> at.width) {
                                                            s.keyboard=keys;s.keyboardPlace=at;
                                                            bool smooth;
                                                            if(in >> smooth)s.smoothMotion=smooth;
                                                        }
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    // Only migrate the unchanged widescreen preset. A trailing field
    // keeps v3 readable on rollback and allows choosing the old values.
    if(!layoutRevision && s.hudSize==100.f && s.skillDrop==58.5f && s.hudCurve==100.f) {
        s.skillDrop=HudPlacement::defaultDrop;
        s.hudCurve=HudPlacement::defaultCurve;
    }
    // Older files do not say whether Depth Mode was used last.
    s.mode=s.cameraOrigin==2?1:2;
    s.clamp();
    // A current profile with immersive=0 just remembers a display toggle.
    // Only an actual positional preset can require the one-time scale cap.
    if(legacy==LegacyScreen::Upgrade && !s.immersive) s.renderScale=std::min(.65f,s.renderScale);
    return s;
}

bool Settings::write(const std::filesystem::path& path) const {
    if (path.empty()) return false;
    auto tmp = path;
    tmp += L".tmp";
    std::ofstream out(tmp, std::ios::trunc);
    out.imbue(std::locale::classic());
    out << "gw2vr 4\n";
    auto copy=*this;
    fields(copy,[&](const char* key,auto* at){out << key << '=' << shown(Slot(at)) << '\n';});
    for(const auto& [key,value]:unknown) out << key << '=' << value << '\n';
    out.close();
    if(!out) return false;
    // The previous file stays as a backup in case the new one is damaged.
    if(isKeyed(path)) {
        auto backup=path;
        backup += L".bak";
        if(ReplaceFileW(path.c_str(),tmp.c_str(),backup.c_str(),REPLACEFILE_IGNORE_MERGE_ERRORS,nullptr,nullptr)) return true;
    }
    return MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}
}
