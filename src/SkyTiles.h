#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vr {
// The source camera observes a subset of a 3 x 2 atlas of cube faces.
// A tile can be skipped only if no ray in it can be observed now AND
// it never held history or we have already processed its last expiry.
// The eye cameras are deliberately absent from these decisions.
class SkyTiles {
public:
    static constexpr unsigned edge=1024, block=32, side=edge/block;
    static constexpr unsigned capacity=6*side*side;
    // Of 100 ms. paintSky keeps 120 steps of 2 s. An observation can be
    // almost one step older than its own label.
    static constexpr unsigned expiryTicks=2420;
    // A direction out of view only ages. Two seconds after it was seen it
    // is refreshed every 0.4 to 0.7 s, not on every capture. The tiles
    // take turns. paintSky needs a visit within 3 s to change the label.
    static constexpr unsigned settled=20,pace=4;
    static constexpr uint32_t historyBit=0x80000000u;
    using Commands=std::array<uint32_t,capacity>;
private:
    // One past the absolute tick. Keep zero as the pristine marker.
    std::array<uint64_t,capacity> last_{},done_{};
    Commands commands_{};
    unsigned count_{};
    struct Plane { float normal[3]; };
public:
    const Commands& commands() const noexcept {return commands_;}
    unsigned count() const noexcept {return count_;}
    void clear() noexcept {last_.fill(0);done_.fill(0);count_=0;}

    // On each face an unnormalized ray is affine in u,v. A side of
    // the pinhole frustum is a half-space in the same coordinates.
    // At a tile centre add the maximum excursion on both tangent axes.
    // Reject only if a single plane excludes the whole tile. This also
    // covers a sliver touching two edges or lying between the corners.
    void plan(const float* x,const float* y,const float* z,const float* lens,
              uint64_t clockMs) noexcept {
        const auto tick=clockMs/100+1;
        Plane planes[4]{};
        for(unsigned i=0;i<3;++i) {
            planes[0].normal[i]=z[i]*lens[0]+x[i];
            planes[1].normal[i]=z[i]*lens[0]-x[i];
            planes[2].normal[i]=z[i]*lens[1]+y[i];
            planes[3].normal[i]=z[i]*lens[1]-y[i];
        }
        count_=0;
        constexpr float step=2.f/side;
        for(unsigned face=0;face<6;++face) {
            const unsigned axis=face/2,u=axis==0?1:0,v=axis==2?1:2;
            float base[4],dx[4],dy[4];
            for(unsigned k=0;k<4;++k) {
                const auto* n=planes[k].normal;
                dx[k]=n[u]*step;
                dy[k]=n[v]*step;
                // Expand beyond the analytical boundary to include
                // rounding of both the dot products and the lens test.
                const float guard=.00002f*(1.f+std::abs(lens[k/2]));
                base[k]=(face%2?-n[axis]:n[axis])-n[u]-n[v]+
                    std::max(dx[k],0.f)+std::max(dy[k],0.f)+guard;
            }
            for(unsigned j=0;j<side;++j) {
                float row[4];
                for(unsigned k=0;k<4;++k) row[k]=base[k]+dy[k]*j;
                for(unsigned i=0;i<side;++i) {
                    const bool outside=row[0]+dx[0]*i<0 || row[1]+dx[1]*i<0 ||
                                       row[2]+dx[2]*i<0 || row[3]+dx[3]*i<0;
                    const auto at=(face*side+j)*side+i;
                    auto& seen=last_[at];
                    if(outside && !seen)continue;
                    if(outside && tick>=seen+settled && tick-seen<expiryTicks &&
                       tick>=done_[at] && tick-done_[at]<pace+at%4)continue;
                    done_[at]=tick;
                    const auto px=axis*edge+i*block,py=(face%2)*edge+j*block;
                    commands_[count_++]=px|(py<<16)|(outside?historyBit:0u);
                    if(!outside) seen=tick;
                    else if(tick>=seen && tick-seen>=expiryTicks)
                        seen=0; // Include the final clearing pass.
                }
            }
        }
    }
};
static_assert(sizeof(SkyTiles::Commands)==1536*16);
// How much the sky has changed since each 2 s step of the label, as a
// factor on encoded colour. The factors come from directions seen twice.
struct SkyGain {
    static constexpr unsigned steps=135,cycle=steps*2*20; // of 2 s and of 100 ms
    std::array<std::array<float,4>,steps> table;
    uint64_t step{};
    SkyGain() noexcept {for(auto& row:table) row.fill(1.f);}
    void advance(uint64_t clockMs) noexcept {
        for(const auto now=clockMs/2000;step<now;) table[++step%steps].fill(1.f);
    }
    // The change is spread evenly over the measured time. Older steps get
    // all of it, younger ones their part. A few samples, or one passing
    // cloud, move it only a little. The next poll measures what is left.
    void learn(const uint32_t* before,const uint32_t* after,uint32_t ages,uint32_t count,uint64_t clockMs) noexcept {
        if(count<8 || !ages) return;
        const float time=float(ages)/count,trust=std::min(1.f,count/400.f);
        float change[3];
        for(unsigned i=0;i<3;++i)
            change[i]=trust*std::log(std::clamp((after[i]+count)/float(before[i]+count),.25f,4.f));
        const auto now=clockMs/2000;
        for(unsigned back=1;back<steps && back<=now;++back) {
            const float part=std::min(1.f,back*20.f/time);
            for(unsigned i=0;i<3;++i) {
                auto& gain=table[(now-back)%steps][i];
                gain=std::clamp(gain*std::exp(part*change[i]),.05f,8.f);
            }
        }
    }
};
static_assert(sizeof(SkyGain::table)==SkyGain::steps*16);
}
