#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vr {
// Finds the keyboard in the room from typing alone. When a key goes down one
// fingertip is on it. The key has a known place on every standard keyboard,
// the hands say where the fingertips are, and only one place of the keyboard
// explains many presses at once. Pure maths, kept in memory only.
// Room axes: x right, y up, z towards the player, metres. The keyboard's own
// origin is the middle of its letter block.
class KeyFinder {
public:
    static constexpr unsigned tips=10;
    struct Place {float x{},y{},z{},turn{};}; // turn about the vertical, radians
    // Counts only. Never which keys.
    struct Report {
        enum class State : uint8_t {Off,Looking,Found,NoHands} state{};
        unsigned used{},fits{},inliers{},heard{},handless{};
        float moved{}; // centimetres, by the last new place
        // With the controllers. laid counts the places found, the newest one
        // is seen from the seat: right, forward, down, turn, width.
        bool asking{},pair{};
        unsigned laid{};
        float rest{},at[5]{};
    };
    // Keys whose place differs between keyboards, or that are too wide to
    // say where the finger is, return false.
    static bool key(unsigned scan,float& x,float& z) noexcept {
        constexpr float pitch=.01905f;
        float u=0,row=0;
        const auto run=[&](unsigned first,unsigned last,float start,float line) {
            if(scan<first || scan>last)return false;
            u=start+float(scan-first);row=line;
            return true;
        };
        if(!(run(0x02,0x0d,1.5f,1.25f) || run(0x10,0x1b,2.f,2.25f) || run(0x1e,0x28,2.25f,3.25f) ||
             run(0x2c,0x35,2.75f,4.25f) || run(0x29,0x29,.5f,1.25f) || run(0x0f,0x0f,.75f,2.25f) ||
             run(0x3a,0x3a,.875f,3.25f) || run(0x01,0x01,.5f,0) || run(0x3b,0x3e,2.5f,0) ||
             run(0x3f,0x42,7.f,0) || run(0x43,0x44,11.5f,0) || run(0x57,0x58,13.5f,0)))return false;
        x=(u-7.5f)*pitch;z=(row-2.625f)*pitch;
        return true;
    }
    static void turned(float turn,float x,float z,float& outX,float& outZ) noexcept {
        const float c=std::cos(turn),s=std::sin(turn);
        outX=c*x+s*z;outZ=c*z-s*x;
    }
    void reset() noexcept {*this={};}
    bool found() const noexcept {return found_;}
    const Place& place() const noexcept {return place_;}
    const Report& report() const noexcept {return report_;}

    // Fingertips of the left hand first, then of the right.
    void add(unsigned scan,const float (&at)[tips][3],unsigned left,unsigned right) noexcept {
        Press p;
        if(!key(scan,p.x,p.z))return;
        // The left third of the keyboard belongs to the left hand. The other
        // one rests on the mouse, where some finger is always near every key.
        if(p.x<-.04f)right=0;
        for(unsigned i=0;i<std::min(left+right,tips);++i)
            if(std::isfinite(at[i][0]) && std::isfinite(at[i][1]) && std::isfinite(at[i][2]))
                std::copy_n(at[i],3,p.tip[p.n++]);
        if(!p.n)return;
        p.key=scan;p.serial=++serial_;
        // A few of every key, so that running forward for minutes does not
        // push out the rest. The oldest of the most frequent key goes first.
        unsigned same=0,most=0,crowd=scan;
        for(unsigned i=0;i<size_;++i) {
            const unsigned n=copies(ring_[i].key);
            if(ring_[i].key==scan)same=n;
            if(n>most) {most=n;crowd=ring_[i].key;}
        }
        if(same<perKey && size_<capacity)ring_[size_++]=p;
        else {
            const unsigned leaving=same>=perKey?scan:crowd;
            Press* old=nullptr;
            for(unsigned i=0;i<size_;++i)if(ring_[i].key==leaving && (!old || ring_[i].serial<old->serial))old=ring_+i;
            *old=p;
        }
        ++report_.used;++fresh_;
        if(!found_ || lost_)return;
        Hit hit;
        misses_=(misses_<<1|unsigned(!nearest(p,place_,hit)))&0xfff;
        unsigned bad=0;
        for(unsigned m=misses_;m;m&=m-1)++bad;
        if(bad<9)return;
        // The keyboard is somewhere else now. Only the last presses count.
        size_=unsigned(std::remove_if(ring_,ring_+size_,[&](const Press& q){return q.serial+12<=serial_;})-ring_);
        lost_=true;misses_=0;fresh_=size_;
    }
    // Seconds on any steady clock. The turn is what a keyboard straight in
    // front of the player has. Early answers are checked soon. True when there is a new place.
    bool step(double now,float straight) noexcept {
        const bool searching=!found_ || lost_;
        if(fresh_<(searching?3u:6u) || (tried_ && now-last_<(searching?1.:report_.fits<3?10.:60.)))return false;
        last_=now;tried_=true;fresh_=0;
        Place next;
        unsigned inliers=0;
        if(!solve(straight,next,inliers))return false;
        ++report_.fits;report_.inliers=inliers;
        lost_=false;misses_=0;
        const float moved=found_?std::hypot(next.x-place_.x,next.y-place_.y,next.z-place_.z):0;
        if(found_ && moved<.01f && std::abs(next.turn-place_.turn)<.04f)return false;
        report_.moved=100*moved;
        place_=next;found_=true;
        return true;
    }
private:
    static constexpr unsigned capacity=40,perKey=6;
    static constexpr float reach=.025f,lift=.03f; // a press further off explains nothing
    static constexpr float turnLimit=.6f;
    static constexpr unsigned least=16; // presses for any answer
    static constexpr float certain=1.f;
    struct Press {float x{},z{},tip[tips][3]{};unsigned n{},key{},serial{};};
    struct Hit {float weight{};const float* tip{};};
    Press ring_[capacity]{};
    unsigned size_{},serial_{},fresh_{},misses_{};
    bool found_{},lost_{},tried_{};
    double last_{};
    Place place_{};
    Report report_{};

    unsigned copies(unsigned key) const noexcept {
        return unsigned(std::count_if(ring_,ring_+size_,[&](const Press& p){return p.key==key;}));
    }
    static bool nearest(const Press& p,const Place& at,Hit& out) noexcept {
        float x,z;
        turned(at.turn,p.x,p.z,x,z);
        return nearest(p,at.x+x,at.y,at.z+z,out);
    }
    static bool nearest(const Press& p,float x,float y,float z,Hit& out) noexcept {
        out={};
        for(unsigned i=0;i<p.n;++i) {
            const auto* t=p.tip[i];
            const float dx=t[0]-x,dy=t[1]-y,dz=t[2]-z;
            const float w=1-(dx*dx+dz*dz)/(reach*reach)-dy*dy/(lift*lift);
            if(w>out.weight)out={w,t};
        }
        return out.tip!=nullptr;
    }
    // How well the presses are explained, less what the hands at the time of
    // other presses explain. A hand at rest has some finger near many keys.
    // Only the right place needs the hand to be where it was each time.
    float score(const Place& at,const unsigned (&other)[capacity],float enough) const noexcept {
        const float c=std::cos(at.turn),s=std::sin(at.turn);
        float sum=0;
        for(unsigned i=0;i<size_ && sum+float(size_-i)>enough;++i) {
            Hit hit;
            const auto& p=ring_[i];
            const float x=at.x+c*p.x+s*p.z,z=at.z+c*p.z-s*p.x;
            if(!nearest(p,x,at.y,z,hit))continue;
            sum+=hit.weight;
            nearest(ring_[other[i]],x,at.y,z,hit);
            sum-=.2f*hit.weight;
        }
        return sum;
    }
    // The same against all other presses, as a multiple of its own scatter.
    float certainty(const Place& at) const noexcept {
        float sum=0,square=0;
        for(unsigned i=0;i<size_;++i) {
            const auto& p=ring_[i];
            float x,z,rest=0;
            unsigned n=0;
            turned(at.turn,p.x,p.z,x,z);
            x+=at.x;z+=at.z;
            Hit own,hit;
            nearest(p,x,at.y,z,own);
            for(unsigned k=0;k<size_;++k)if(ring_[k].key!=p.key) {nearest(ring_[k],x,at.y,z,hit);rest+=hit.weight;++n;}
            const float d=own.weight-rest/float(std::max(n,1u));
            sum+=d;square+=d*d;
        }
        const float mean=sum/size_,var=square/size_-mean*mean;
        return mean/std::sqrt(std::max(var,.0001f)/size_);
    }
    // Weighted least squares with the fingertip that fits each press. A weak
    // pull towards straight decides where the keys in use cannot.
    void refine(Place& at,float straight) const noexcept {
        for(unsigned round=0;round<8;++round) {
            Hit hits[capacity];
            float w=0,px=0,py=0,pz=0,kx=0,kz=0;
            for(unsigned i=0;i<size_;++i)if(nearest(ring_[i],at,hits[i])) {
                const float v=hits[i].weight;
                w+=v;px+=v*hits[i].tip[0];py+=v*hits[i].tip[1];pz+=v*hits[i].tip[2];
                kx+=v*ring_[i].x;kz+=v*ring_[i].z;
            }
            if(!(w>1))return;
            px/=w;py/=w;pz/=w;kx/=w;kz/=w;
            float cross=0,dot=.0144f;
            for(unsigned i=0;i<size_;++i)if(hits[i].tip) {
                float x,z;
                turned(straight,ring_[i].x-kx,ring_[i].z-kz,x,z);
                const float tx=hits[i].tip[0]-px,tz=hits[i].tip[2]-pz;
                cross+=hits[i].weight*(tx*z-tz*x);dot+=hits[i].weight*(tx*x+tz*z);
            }
            at.turn=straight+std::clamp(std::atan2(cross,dot),-turnLimit,turnLimit);
            float x,z;
            turned(at.turn,kx,kz,x,z);
            at.x=px-x;at.y=py;at.z=pz-z;
        }
    }
    bool solve(float straight,Place& out,unsigned& inliers) const noexcept {
        unsigned order[capacity],first=0,keys=0;
        float mx=0,mz=0,spread=0;
        for(unsigned i=0;i<size_;++i) {mx+=ring_[i].x/size_;mz+=ring_[i].z/size_;}
        // One press of every key first, then the others.
        for(unsigned pass=0;pass<2;++pass)for(unsigned i=0;i<size_;++i) {
            const bool repeated=std::any_of(ring_,ring_+i,[&](const Press& p){return p.key==ring_[i].key;});
            if(repeated!=(pass==1))continue;
            order[first++]=i;keys+=!pass;
            spread+=(ring_[i].x-mx)*(ring_[i].x-mx)+(ring_[i].z-mz)*(ring_[i].z-mz);
        }
        if(size_<least || keys<4)return false;
        unsigned other[capacity];
        for(unsigned i=0;i<size_;++i) {
            other[i]=(i+1+i%5)%size_;
            while(ring_[other[i]].key==ring_[i].key)other[i]=(other[i]+1)%size_;
        }
        // Every fingertip of a dozen presses proposes a place. Turns are only
        // tried when the keys are far enough apart to tell them.
        const int turns=spread/size_>.04f*.04f?3:0;
        struct Guess {Place at;float score;} best[12]{};
        // Places are compared where the keys in use are.
        const auto apart=[&](const Place& a,const Place& b,float limit) {
            float ax,az,bx,bz;
            turned(a.turn,mx,mz,ax,az);turned(b.turn,mx,mz,bx,bz);
            return std::hypot(a.x+ax-b.x-bx,a.z+az-b.z-bz)>limit;
        };
        for(unsigned o=0;o<std::min(first,12u);++o)for(int t=-turns;t<=turns;++t) {
            const auto& p=ring_[order[o]];
            Guess g;
            g.at.turn=straight+.1745f*float(t);
            float x,z;
            turned(g.at.turn,p.x,p.z,x,z);
            for(unsigned i=0;i<p.n;++i) {
                g.at.x=p.tip[i][0]-x;g.at.y=p.tip[i][1];g.at.z=p.tip[i][2]-z;
                g.score=score(g.at,other,best[11].score);
                if(g.score<=best[11].score)continue;
                // Keep the best of each neighbourhood.
                unsigned slot=11;
                for(unsigned k=0;k<12;++k)if(best[k].score>0 && !apart(best[k].at,g.at,.012f)) {slot=k;break;}
                if(g.score<=best[slot].score)continue;
                best[slot]=g;
                for(;slot && best[slot].score>best[slot-1].score;--slot)std::swap(best[slot],best[slot-1]);
            }
        }
        unsigned winner=0;
        for(unsigned k=0;k<12;++k)if(best[k].score>0) {
            refine(best[k].at,straight);
            best[k].score=score(best[k].at,other,-99);
            if(best[k].score>best[winner].score)winner=k;
        }
        // A keyboard shifted by one key must explain clearly less.
        for(const auto& g:best)
            if(g.score>.85f*best[winner].score && apart(g.at,best[winner].at,.013f))return false;
        out=best[winner].at;
        unsigned seen[capacity]{},different=0;
        inliers=0;
        for(unsigned i=0;i<size_;++i) {
            Hit hit;
            if(!nearest(ring_[i],out,hit))continue;
            ++inliers;
            if(std::find(seen,seen+different,ring_[i].key)==seen+different)seen[different++]=ring_[i].key;
        }
        return different>=4 && 5*inliers>=3*size_ && certainty(out)>=certain;
    }
};
} // namespace vr
