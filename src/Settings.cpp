#include "Settings.h"
#include "EyeResolution.h"
#include "HudPlacement.h"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <locale>
#include <windows.h>

namespace vr {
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
    nameSize=safe(nameSize,75.f,200.f,defaults.nameSize);
    strength = safe(strength, 0.f, 1.f, defaults.strength);
    focus = safe(focus, 1.f, 20.f, defaults.focus);
    worldScale = safe(worldScale, .5f, 2.f, defaults.worldScale);
    renderScale = safe(renderScale, .42f, 2.f, defaults.renderScale);
    if(eyePixels<minCustomSide || eyePixels>maxEyeSide) eyePixels=0;
    if(detail>2) detail=defaults.detail;
    // Value 1 used to mean a second form of fixed zoom. All old fixed
    // presets now use wheel control. Preserve the v3 fields for rollback.
    if(cameraOrigin!=2) cameraOrigin=defaults.cameraOrigin;
    behind=safe(behind,1.f,16.f,defaults.behind);
    above=safe(above,1.f,10.f,defaults.above);
    cursorSpeed=safe(cursorSpeed,50.f,300.f,defaults.cursorSpeed);
    keyboardPlace.right=safe(keyboardPlace.right,-.6f,.6f,0.f);
    keyboardPlace.forward=safe(keyboardPlace.forward,.1f,1.f,.42f);
    keyboardPlace.down=safe(keyboardPlace.down,.15f,1.f,.42f);
    keyboardPlace.width=safe(keyboardPlace.width,.25f,1.2f,.56f);
    turnSensitivity=safe(turnSensitivity,25.f,200.f,defaults.turnSensitivity);
}

Settings Settings::read(const std::filesystem::path& path) {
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
                                                    s.menus=windows;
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
    s.clamp();
    return s;
}

bool Settings::write(const std::filesystem::path& path) const {
    if (path.empty()) return false;
    auto tmp = path;
    tmp += L".tmp";
    std::ofstream out(tmp, std::ios::trunc);
    out.imbue(std::locale::classic());
    out << "3\n" << width << ' ' << distance << ' ' << height << ' ' << cursor
        << ' ' << stereo << ' ' << strength << ' ' << focus << '\n'
        << immersive << ' ' << worldScale << ' ' << renderScale << ' ' << hud << '\n'
        << lockHeading << ' ' << surround << ' ' << desk << ' ' << horizontal << ' ' << detail
        << ' ' << behind << ' ' << above << ' ' << effects
        << ' ' << cameraOrigin << ' ' << worldCursor << ' ' << arrowTurn << ' ' << turnSensitivity
        << ' ' << wheelZoom << ' ' << eyePixels << '\n'
        << gameHud << ' ' << worldLabels << ' ' << hudSize << ' ' << skillDrop << ' ' << hudCurve << ' ' << nameSize << ' ' << adaptiveWorld << " 1 " << menus << ' ' << cursorSpeed << '\n'
        << keyboard << ' ' << keyboardPlace.right << ' ' << keyboardPlace.forward << ' ' << keyboardPlace.down << ' ' << keyboardPlace.width << ' ' << smoothMotion << '\n';
    out.close();
    return out && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
}
}
