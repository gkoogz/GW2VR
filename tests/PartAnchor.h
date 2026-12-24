#pragma once
#include "SceneryMotion.h"

namespace vr {
// Where a draw hangs in the world. GW2 often uses one world-to-clip matrix
// for many draws and puts the place of each object, or of its bones, in
// later registers. The origin of the projection is then the origin of the
// map. Find the first later transform that ends up near the player.
struct PartAnchor {
    using Point=scenery::Point;
    static constexpr float reach=7;
    // Palettes start early. A rigid object needs far fewer rows.
    static constexpr unsigned maxRows=128,rigidRows=40;
    scenery::Rigid root;
    Point scale;
    Point feet;
    Point center; // the player in the units of the constants
    float box{};
    PartAnchor(const scenery::Placement& view,const ClipSource& clip,const scenery::Rigid& camera,Point player) noexcept
        :root(view.model.then(camera)),scale(view.scale*(1.f/clip.unitsPerMeter)),feet(player) {
        const auto p=root.local(player);
        center={p.x/scale.x,p.y/scale.y,p.z/scale.z};
        box=1.01f*reach/std::min({scale.x,scale.y,scale.z});
    }
    // Constants to metres from the player's feet, along world axes.
    Point local(Point t) const noexcept {
        return root.world({t.x*scale.x,t.y*scale.y,t.z*scale.z})-feet;
    }
    static bool close(Point p) noexcept {return p.norm2()<reach*reach;} // false for NaN
    // The key is the first register and the storage order. Zero is none.
    // Most rows fail the distance test, so do that before the axes.
    bool at(const uint8_t* data,unsigned rows,unsigned key,Point& out) const noexcept {
        if(!key) return false;
        const unsigned row=(key-1)/2;
        const bool columns=(key-1)&1;
        if(row+(columns?4:3)>rows) return false;
        float m[16];
        std::memcpy(m,data+16*row,columns?64:48);
        const Point t=columns ? Point::read(m+12) : Point{m[3],m[7],m[11]};
        out=local(t);
        if(!close(out)) return false;
        scenery::RigidBlock block;
        if(!columns) return block.read(data+16*row);
        if(m[3]!=0 || m[7]!=0 || m[11]!=0 || m[15]!=1) return false;
        const float r[]{m[0],m[4],m[8],m[12],m[1],m[5],m[9],m[13],m[2],m[6],m[10],m[14]};
        return block.read(reinterpret_cast<const uint8_t*>(r));
    }
    unsigned find(const uint8_t* data,unsigned bytes,unsigned first,Point& out,unsigned limit=maxRows) const noexcept {
        const unsigned rows=std::min(bytes/16,limit);
        // Thousands of draws pass here and nearly all are far away.
        const auto beside=[&](const uint8_t* x,const uint8_t* y,const uint8_t* z) {
            float a,b,c;
            std::memcpy(&a,x,4);
            if(!(std::abs(a-center.x)<=box)) return false;
            std::memcpy(&c,z,4);
            if(!(std::abs(c-center.z)<=box)) return false;
            std::memcpy(&b,y,4);
            return std::abs(b-center.y)<=box;
        };
        for(unsigned r=first;r+3<=rows;++r) {
            const auto* p=data+16*r;
            if(beside(p+12,p+28,p+44) && at(data,rows,2*r+1,out)) return 2*r+1;
            if(r+4<=rows && beside(p+48,p+52,p+56) && at(data,rows,2*r+2,out)) return 2*r+2;
        }
        return 0;
    }
    // A palette moves every bone, and an arm can throw the shared origin
    // about. The middle one of several is steady. Returns the bones used.
    unsigned middle(const uint8_t* data,unsigned bytes,unsigned key,Point& out) const noexcept {
        const unsigned rows=std::min(bytes/16,maxRows),columns=(key-1)&1;
        std::array<float,8> x,y,z;
        unsigned n=0;
        for(unsigned r=(key-1)/2,end=std::min(rows,r+96);r+3<=end && n<x.size();) {
            Point p;
            if(!at(data,rows,2*r+1+columns,p)) {++r;continue;}
            x[n]=p.x;y[n]=p.y;z[n++]=p.z;
            r+=4;
        }
        if(n<3) return n;
        const auto half=[n](std::array<float,8>& v) {
            std::nth_element(v.begin(),v.begin()+n/2,v.begin()+n);
            return v[n/2];
        };
        out={half(x),half(y),half(z)};
        return n;
    }
};

// Evidence that something travels with the player, from places relative to
// his feet. Compare its own movement in the world with his.
struct TravelTrace {
    using Point=scenery::Point;
    enum class Sign : uint8_t { Unknown, With, Still };
    Point feet{},at{},last{};
    bool set{};
    float path{};          // metres covered together without a doubt
    float low{},high{};    // distance from the player's axis on that path
    float apart{};         // metres he covered while it stayed behind
    static float radius(Point p) noexcept {return std::hypot(p.x,p.z);}
    void start(Point where,Point player) noexcept {feet=last=player;at=where;set=true;}
    // Places are exact only if this scene's camera was confirmed by its
    // draws. Otherwise wait for a distance no camera error can explain.
    Sign observe(Point where,Point player,bool exact) noexcept {
        if(!set) {start(where,player);low=high=radius(where);return Sign::Unknown;}
        // While he stands still, whatever else moves proves nothing.
        const bool resting=scenery::nearPoint(player,last,.01f);
        last=player;
        if(resting) {start(where,player);return Sign::Unknown;}
        const auto moved=player-feet;
        const float d2=moved.norm2();
        if(!(d2>=.0625f)) return Sign::Unknown;
        const auto own=where-at+moved;
        const float d=std::sqrt(d2),share=own.dot(moved)/d2;
        const float miss=std::sqrt((own-moved).norm2()),own2=own.norm2();
        auto sign=Sign::Unknown;
        if(exact && own2<=.04f*.04f) sign=Sign::Still;
        else if(exact && miss<=.1f+.3f*d && share>=.6f) sign=Sign::With;
        else if(d<1) return sign;
        else if(share>=.7f && share<=1.4f) sign=Sign::With;
        else if(share<=.5f) sign=Sign::Still;
        start(where,player);
        const float r=radius(where);
        if(sign==Sign::With) {
            if(!path) low=high=r;
            low=std::min(low,r);high=std::max(high,r);
            path+=d;apart=0;
        } else if(sign==Sign::Still) {apart+=d;path=0;low=high=r;}
        else {path=0;low=high=r;}
        return sign;
    }
};
} // namespace vr
