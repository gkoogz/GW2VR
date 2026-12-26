#pragma once
#include "rig/CopyCensus.h"
// Test rig only: time stamps on the graphics card for whole pictures of the
// game. A span also contains whatever else used the card meanwhile (our own
// eyes above all) and gaps in which it waited for the game's processor. So the
// lower quarter is given beside the mean, and neither is pure work of the game.
// Asked for later, never waited for and never flushed.
#include <windows.h>
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace vr {
class PictureClock {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
public:
    // First shadow map, linear depth, end of the surfaces, finished world, end of the picture.
    enum Mark : unsigned {Start,Depth,Surface,World,End,Marks};
    static constexpr unsigned kinds=6; // captured, full, spare at levels 1 to 4
    // One picture as the card reported it, for laying it over the work of the eyes.
    struct Result {
        UINT64 ticks[Marks]{},frequency{};
        unsigned came{};      // bit per mark that was really seen. One that was not has the ticks of the next
        int kind{};           // 0 captured, 1 full, 2 to 5 spare at levels 1 to 4
        LONGLONG issued{};    // QueryPerformanceCounter when the start was stamped
    };
    void (*read)(const Result&){}; // on the game's thread, for every picture that could be read
private:
    struct Set {
        Ptr<ID3D11Query> frame;
        std::array<Ptr<ID3D11Query>,Marks> at;
        unsigned set{},came{};int kind{};
        LONGLONG issued{};
        bool asked{};
        copies::Picture transfers;
    };
    std::array<Set,8> sets_;
    Set* now_{};
    unsigned next_{};
    std::array<std::array<std::vector<float>,Marks>,kinds> times_; // [0] whole, then the four pieces
public:
    copies::Summary transfers;
    bool running() const noexcept {return now_!=nullptr;}
    bool has(Mark m) const noexcept {return now_ && (now_->set>>m)&1;}
    // A boundary that never came is set together with the next one.
    void stamp(ID3D11DeviceContext* c,Mark m) noexcept {
        if(!now_ || has(m)) return;
        now_->came|=1u<<m;
        if(m>=Depth) copies::current.surface=m==Depth;
        if(!has(Start)) {LARGE_INTEGER t;QueryPerformanceCounter(&t);now_->issued=t.QuadPart;}
        for(unsigned k=0;k<=unsigned(m);++k) if(!((now_->set>>k)&1)) {c->End(now_->at[k].Get());now_->set|=1u<<k;}
    }
    void open(ID3D11DeviceContext* c,int kind) noexcept {
        auto& q=sets_[next_];
        if(!now_) copies::current={};
        if(now_ || q.asked) return; // the card is far behind: leave this picture out
        if(!q.frame) {
            Ptr<ID3D11Device> device;c->GetDevice(&device);
            D3D11_QUERY_DESC d{D3D11_QUERY_TIMESTAMP_DISJOINT,0},t{D3D11_QUERY_TIMESTAMP,0};
            Set made;
            if(FAILED(device->CreateQuery(&d,&made.frame))) return;
            for(auto& a:made.at) if(FAILED(device->CreateQuery(&t,&a))) return;
            q=made;
        }
        next_=(next_+1)%unsigned(sets_.size());
        q.set=q.came=0;q.kind=kind;
        c->Begin(q.frame.Get());
        now_=&q;
        copies::begin();
    }
    void close(ID3D11DeviceContext* c) noexcept {
        if(!now_) return;
        stamp(c,End);
        c->End(now_->frame.Get());
        now_->transfers=copies::close();
        now_->asked=true;now_=nullptr;
    }
    void collect(ID3D11DeviceContext* c) noexcept {
        for(auto& q:sets_) if(q.asked) {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT d{};
            if(c->GetData(q.frame.Get(),&d,sizeof d,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK) continue;
            UINT64 t[Marks]{};
            bool all=true;
            for(unsigned i=0;i<Marks && all;++i) all=c->GetData(q.at[i].Get(),t+i,sizeof t[i],D3D11_ASYNC_GETDATA_DONOTFLUSH)==S_OK;
            if(!all) continue;
            q.asked=false;
            if(d.Disjoint || !d.Frequency || t[End]<t[Start]) continue;
            constexpr auto required=(1u<<Depth)|(1u<<Surface);
            if((q.came&required)==required && t[Surface]>=t[Depth])
                transfers.include(q.transfers,q.kind,1000.*double(t[Surface]-t[Depth])/double(d.Frequency));
            if(read) {
                Result out;
                std::copy(std::begin(t),std::end(t),out.ticks);
                out.frequency=d.Frequency;out.came=q.came;out.kind=q.kind;out.issued=q.issued;
                read(out);
            }
            if(!(q.came&~(1u<<End))) continue; // no world in it, only an end
            auto& out=times_[size_t(q.kind)];
            if(out[0].size()>=600) continue;
            const double ms=1000./double(d.Frequency);
            out[0].push_back(float(double(t[End]-t[Start])*ms));
            for(unsigned i=1;i<Marks;++i) out[i].push_back(t[i]>=t[i-1]?float(double(t[i]-t[i-1])*ms):0.f);
        }
    }
    std::string report() {
        static constexpr const char* names[kinds]{"captured","full","spare-1","spare-2","spare-3","spare-4"};
        char line[96];
        std::string out=" Card ms per picture, mean (lower quarter), whole = to depth + to surface end + to world end + interface:";
        for(size_t k=0;k<kinds;++k) if(!times_[k][0].empty()) {
            std::snprintf(line,sizeof line," %s x%zu",names[k],times_[k][0].size());out+=line;
            for(size_t i=0;i<Marks;++i) {
                auto& v=times_[k][i];
                double mean=0;for(float x:v) mean+=x;
                std::nth_element(v.begin(),v.begin()+ptrdiff_t(v.size()/4),v.end());
                std::snprintf(line,sizeof line,"%s%.2f (%.2f)",i==0?" ":i==1?" = ":" + ",mean/double(v.size()),v[v.size()/4]);out+=line;
                v.clear();
            }
            out+=";";
        }
        return out;
    }
};
} // namespace vr
