#pragma once
#include "View.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {
// What Windows says about the foreground. These reads never send a message,
// so a game that has stopped answering cannot hold up the headset.
struct Foreground {
    bool window{};    // some window has the foreground
    bool ours{};      // it belongs to the game's process
    bool minimised{}; // the game window is an icon
    static Foreground read(HWND game) noexcept;
};

// Did the game lose the foreground? Runs on the headset thread, because a
// game in the background may stop presenting altogether.
class FocusWatch {
public:
    // Windows has no foreground window for a moment on every switch.
    static constexpr uint64_t graceMs=1000;
    struct State {bool lost{},minimised{};};
    State step(bool known,const Foreground& f,uint64_t now) noexcept {
        if(!known) {*this={};return {};}
        if(f.window) {
            nobodySince_=0;
            state_.lost=!f.ours;
        } else {
            if(!nobodySince_ || now<nobodySince_)nobodySince_=now;
            if(now-nobodySince_>graceMs)state_.lost=true;
        }
        state_.minimised=state_.lost && f.minimised;
        return state_;
    }
private:
    State state_{};
    uint64_t nobodySince_{};
};

// When the notice shows and where it hangs. Positions are metres in the
// recentred seat, right, up and back. No graphics state lives here.
class FocusNotice {
public:
    static constexpr uint64_t delayMs=900;   // a quick look elsewhere stays quiet
    static constexpr float inMs=350,outMs=180;
    static constexpr float distance=1.6f;    // nearer than the game's interface
    static constexpr float leaveDegrees=12,arriveDegrees=2,easeSeconds=.25f,maxPitch=60;
    static constexpr int64_t turnNs=1'600'000'000;

    struct Input {
        bool enabled{};
        bool eligible{}; // True VR has something to show
        bool lost{},minimised{};
        uint64_t now{};
    };
    struct Picture {
        float opacity{};
        float phase{};    // spinner angle, clockwise radians
        bool minimised{};
        float centre[3]{},right[3]{1,0,0},up[3]{0,1,0};
    };

    void reset() noexcept {*this={};}
    float step(const Input& in) noexcept {
        if(!in.lost)lostSince_=0;
        else if(!lostSince_ || in.now<lostSince_)lostSince_=in.now;
        // Keep the wording while it fades away.
        if(in.lost)picture_.minimised=in.minimised;
        const bool wanted=in.enabled && in.eligible && in.lost && in.now-lostSince_>=delayMs;
        // One bounded fade. A long gap between headset frames is no jump.
        const float ms=last_ && in.now>last_ ? float(std::min<uint64_t>(in.now-last_,34)) : 0.f;
        last_=in.now;
        auto& o=picture_.opacity;
        o=wanted ? std::min(1.f,o+ms/inMs) : std::max(0.f,o-ms/outMs);
        if(!o)placed_=false;
        return o;
    }
    bool visible() const noexcept {return picture_.opacity>0;}
    const Picture& picture() const noexcept {return picture_;}

    // Once per pair, before the first eye. The notice waits inside a dead
    // zone and then glides after the head. It is always level.
    void follow(const Eye& left,const Eye& right,float worldScale,int64_t displayNs,uint64_t now) noexcept {
        if(!visible())return;
        // The same instant for both eyes.
        picture_.phase=float(double(displayNs%turnNs)*(6.283185307179586/double(turnNs)));
        float yaw,pitch;
        if(direction(left,right,yaw,pitch)) {
            pitch=std::clamp(pitch,-maxPitch*rad,maxPitch*rad);
            if(!placed_) {yaw_=yaw;pitch_=pitch;placed_=true;gliding_=false;}
            else {
                const float dt=float(std::min<uint64_t>(now>placedAt_?now-placedAt_:0,100))*.001f;
                const float off=apart(yaw,pitch);
                if(off>leaveDegrees*rad)gliding_=true;
                if(off<arriveDegrees*rad)gliding_=false;
                if(gliding_) {
                    const float part=1-std::exp(-dt/easeSeconds);
                    yaw_=std::remainder(yaw_+part*std::remainder(yaw-yaw_,6.2831853f),6.2831853f);
                    pitch_+=part*(pitch-pitch_);
                }
            }
            placedAt_=now;
        }
        const float sy=std::sin(yaw_),cy=std::cos(yaw_),sp=std::sin(pitch_),cp=std::cos(pitch_);
        const float ahead[]{sy*cp,sp,-cy*cp};
        for(int i=0;i<3;++i)
            picture_.centre[i]=.5f*worldScale*(left.position[i]+right.position[i])+distance*ahead[i];
        picture_.right[0]=cy;picture_.right[1]=0;picture_.right[2]=sy;
        picture_.up[0]=-sy*sp;picture_.up[1]=cp;picture_.up[2]=cy*sp;
    }
    float yaw() const noexcept {return yaw_;}
    float pitch() const noexcept {return pitch_;}
private:
    static constexpr float rad=.017453292519943295f;
    float apart(float yaw,float pitch) const noexcept {
        const float c=std::sin(pitch)*std::sin(pitch_)+std::cos(pitch)*std::cos(pitch_)*std::cos(yaw-yaw_);
        return std::acos(std::clamp(c,-1.f,1.f));
    }
    // One head direction for both eyes, including canted displays.
    static bool direction(const Eye& left,const Eye& right,float& yaw,float& pitch) noexcept {
        float dot=0,sum=0,q[4];
        for(int i=0;i<4;++i)dot+=left.orientation[i]*right.orientation[i];
        for(int i=0;i<4;++i) {
            q[i]=left.orientation[i]+(dot<0?-1.f:1.f)*right.orientation[i];
            sum+=q[i]*q[i];
        }
        if(!(sum>.01f && std::isfinite(sum)))return false;
        const float n=1/std::sqrt(sum);
        const float x=q[0]*n,y=q[1]*n,z=q[2]*n,w=q[3]*n;
        const float ahead[]{-2*(x*z+w*y),-2*(y*z-w*x),-(1-2*(x*x+y*y))};
        pitch=std::asin(std::clamp(ahead[1],-1.f,1.f));
        // Looking straight up or down, the way ahead has no heading of its
        // own. The head's right side still does.
        if(std::hypot(ahead[0],ahead[2])>.35f)yaw=std::atan2(ahead[0],-ahead[2]);
        else yaw=std::atan2(2*(x*z-w*y),1-2*(y*y+z*z));
        return true;
    }
    Picture picture_{};
    uint64_t lostSince_{},last_{},placedAt_{};
    float yaw_{},pitch_{};
    bool placed_{},gliding_{};
};

// Draws the notice into one finished eye image. One small quad, its own
// states and shaders, and no depth. Alpha outside the quad is untouched.
class FocusNoticePainter {
public:
    static constexpr float halfWidth=.46f,halfHeight=.29f; // metres
    // Clip-space corner of the quad for one eye. u and v run from -1 to 1.
    static bool corner(const Eye&,float worldScale,const FocusNotice::Picture&,float u,float v,float out[4]) noexcept;
    bool init(ID3D11Device*) noexcept;
    bool draw(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned w,unsigned h,
              const Eye&,float worldScale,const FocusNotice::Picture&) noexcept;
    bool lettering() const noexcept {return bool(text_);}
private:
    struct Constants;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11VertexShader> vs_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> ps_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> constants_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> text_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler_;
    Microsoft::WRL::ComPtr<ID3D11BlendState> blend_;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth_;
    Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster_;
    bool ready_{};
};
} // namespace vr
