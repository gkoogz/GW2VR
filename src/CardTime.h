#pragma once
#include <d3d11.h>
#include <windows.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <vector>

namespace vr {
// Who has the graphics card, second by second: the game's own pictures, our
// eyes, or neither of the two (the headset's compositor, the video encoder, or
// nobody). A timestamp is a time on the clock of the card, not work. While our
// eyes go in between, a picture of the game takes that much longer. So the two
// are laid over each other on that clock, and what is shared is ours, because
// our device has the higher priority.
//
// What this can't see: a gap inside a picture of the game in which the card
// waits for its commands. That counts as the game's. Its number is therefore a
// most, and "neither" a least.
struct CardShare {
    // Ends of the parts of a picture of the game, in this order: up to the
    // linear depth, up to the end of the surface pass, of the world, of all.
    enum Part:unsigned {Solid,Light,Finishing,Interface,parts};
    static constexpr const char* names[parts]{"shadows and solid","light and effects","finishing","interface"};
    float seconds{};                  // looked at, on the clock of the card
    unsigned pictures{},pairs{};      // of the game, of our eyes
    float game{},eyes{},neither{};    // ms in each second
    float picture{},longest{};        // ms per picture of the game, without our eyes
    // The same by what became of the picture: a world for the eyes, nothing
    // although drawn in full, or drawn without what nobody would see.
    enum Kind:unsigned {World,Full,Spare,kinds};
    float each[kinds]{};
    unsigned count[kinds]{},split{};  // and how many carried their parts
    std::array<float,parts> part{};   // ms per picture, without our eyes
    unsigned missed{};                // not measured, the last results were still out
    bool shared{};                    // both devices use one clock, otherwise there is no share to tell
    int describe(char* out,size_t size,unsigned serial) const noexcept {
        int n=std::snprintf(out,size,"Card %u. Of each second the game %.0f ms, eyes %.0f, neither %.0f, over %.1f s%s. Game pictures %u at %.2f ms, longest %.2f. Taken as a world %u at %.2f, full %u at %.2f, spared %u at %.2f. Eye pairs %u. Not measured %u.",
            serial,game,eyes,neither,seconds,shared?"":" (clocks differ, not comparable)",pictures,picture,longest,
            count[World],each[World],count[Full],each[Full],count[Spare],each[Spare],pairs,missed);
        if(split) for(unsigned i=0;i<parts && n>0 && n<int(size)-48;++i)
            n+=std::snprintf(out+n,size-n,"%s %s %.2f",i?",":" Parts, ms:",names[i],part[i]);
        return n;
    }
};
class CardLedger {
public:
    struct Span {
        double from{},to{};   // ms on the clock of the card
        double issued{};      // ms on the clock of the processor, when `from` was asked for
        unsigned kind{CardShare::Full},marks{};
        std::array<double,CardShare::parts> mark{}; // the end of each part, 0 if it did not occur
    };
private:
    static constexpr size_t most=2048;
    std::mutex lock_;
    std::vector<Span> game_,eyes_;
    unsigned missed_{};
    static double covered(const std::vector<Span>& busy,double from,double to) noexcept {
        double sum=0;
        auto it=std::upper_bound(busy.begin(),busy.end(),from,[](double t,const Span& s){return t<s.to;});
        for(;it!=busy.end() && it->from<to;++it) sum+=std::max(0.,std::min(to,it->to)-std::max(from,it->from));
        return sum;
    }
    // Two threads can draw for the headset. Whatever overlaps counts once.
    static void join(std::vector<Span>& s) {
        std::sort(s.begin(),s.end(),[](const Span& a,const Span& b){return a.from<b.from;});
        size_t n=0;
        for(const auto& x:s) {
            if(n && x.from<s[n-1].to) s[n-1].to=std::max(s[n-1].to,x.to);
            else s[n++]=x;
        }
        s.resize(n);
    }
    static double offset(const std::vector<Span>& s) noexcept {
        double least=1e300;
        for(const auto& x:s) least=std::min(least,x.from-x.issued);
        return least;
    }
public:
    // Whole seconds first: the ticks of a card that ran for days need more
    // digits than a double has.
    static double ms(uint64_t ticks,uint64_t frequency) noexcept {
        return 1000.*(double(ticks/frequency)+double(ticks%frequency)/double(frequency));
    }
    void add(bool eyes,const Span& s) noexcept {
        if(!(s.to>s.from)) return;
        const std::lock_guard hold(lock_);
        auto& to=eyes?eyes_:game_;
        try {if(to.size()<most) to.push_back(s);else ++missed_;} catch(...) {++missed_;}
    }
    void miss() noexcept {const std::lock_guard hold(lock_);++missed_;}
    void clear() noexcept {const std::lock_guard hold(lock_);game_.clear();eyes_.clear();missed_=0;}
    CardShare take() {
        std::vector<Span> game,eyes;
        CardShare out;
        {
            const std::lock_guard hold(lock_);
            game.swap(game_);eyes.swap(eyes_);
            out.missed=missed_;missed_=0;
        }
        out.pictures=unsigned(game.size());out.pairs=unsigned(eyes.size());
        if(game.size()<2) return out;
        // The same card gives every device one clock. If it doesn't, its times
        // are off by far more than the wait for the card.
        out.shared=!eyes.empty() && std::abs(offset(game)-offset(eyes))<250;
        join(eyes);
        std::sort(game.begin(),game.end(),[](const Span& a,const Span& b){return a.from<b.from;});
        if(!out.shared) eyes.clear();
        double sum=0,kind[CardShare::kinds]{},inside=0,last=game.front().from;
        // Only while both were heard of, or the edge would look like idle time.
        const double lo=eyes.empty()?game.front().from:std::max(game.front().from,eyes.front().from);
        const double hi=eyes.empty()?game.back().to:std::min(game.back().to,eyes.back().to);
        for(const auto& g:game) {
            const double own=g.to-g.from-covered(eyes,g.from,g.to);
            sum+=own;out.longest=std::max(out.longest,float(own));
            const auto k=std::min<unsigned>(g.kind,CardShare::Spare);
            kind[k]+=own;++out.count[k];
            // Pictures follow each other on the card. Never count a time twice.
            const double a=std::max({g.from,lo,last}),b=std::min(g.to,hi);
            if(b>a) {inside+=b-a-covered(eyes,a,b);last=b;}
            if(g.marks) {
                ++out.split;
                double before=g.from;
                for(unsigned i=0;i<CardShare::parts;++i) if(g.mark[i]>before) {
                    out.part[i]+=float(g.mark[i]-before-covered(eyes,before,g.mark[i]));
                    before=g.mark[i];
                }
            }
        }
        const auto n=float(game.size());
        out.picture=float(sum)/n;
        for(unsigned k=0;k<CardShare::kinds;++k) if(out.count[k]) out.each[k]=float(kind[k]/out.count[k]);
        if(out.split) for(auto& p:out.part) p/=float(out.split);
        if(hi>lo) {
            const double k=1000/(hi-lo);
            out.seconds=float((hi-lo)/1000);
            out.game=float(inside*k);out.eyes=float(covered(eyes,lo,hi)*k);
            out.neither=std::max(0.f,1000-out.game-out.eyes);
        }
        return out;
    }
};
inline CardLedger cardLedger;

// Start and end of one stretch of work on one device, again and again. Results
// are looked at when the next one begins. It never waits and never flushes: if
// all sets are still out, that stretch is not measured.
class CardStamps {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Set {
        Ptr<ID3D11Query> clock,from,to;
        double issued{};
        bool out{};
    };
    std::array<Set,12> sets_;
    ID3D11Device* device_{}; // to compare only, the queries hold it
    Set* open_{};
    ID3D11DeviceContext* ctx_{};
    const bool eyes_;
    bool broken_{};
public:
    static double now() noexcept {
        LARGE_INTEGER t,f;QueryPerformanceCounter(&t);QueryPerformanceFrequency(&f);
        return 1000.*double(t.QuadPart)/double(f.QuadPart);
    }
private:
    static bool make(ID3D11Device* d,D3D11_QUERY kind,Ptr<ID3D11Query>& q) noexcept {
        const D3D11_QUERY_DESC desc{kind,0};
        return q || SUCCEEDED(d->CreateQuery(&desc,&q));
    }
    void collect(ID3D11DeviceContext* c) noexcept {
        constexpr UINT flags=D3D11_ASYNC_GETDATA_DONOTFLUSH;
        for(auto& s:sets_) if(s.out) {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT f{};
            UINT64 a{},b{};
            auto hr=c->GetData(s.clock.Get(),&f,sizeof f,flags);
            if(hr==S_OK) hr=c->GetData(s.from.Get(),&a,sizeof a,flags);
            if(hr==S_OK) hr=c->GetData(s.to.Get(),&b,sizeof b,flags);
            if(hr==S_FALSE) continue;
            s.out=false;
            if(hr!=S_OK || f.Disjoint || !f.Frequency || b<=a) {cardLedger.miss();continue;}
            CardLedger::Span span;
            span.from=CardLedger::ms(a,f.Frequency);span.to=CardLedger::ms(b,f.Frequency);span.issued=s.issued;
            cardLedger.add(eyes_,span);
        }
    }
public:
    explicit CardStamps(bool eyes) noexcept:eyes_(eyes) {}
    void reset() noexcept {sets_={};open_=nullptr;ctx_=nullptr;device_=nullptr;broken_=false;}
    bool open() const noexcept {return open_!=nullptr;}
    void begin(ID3D11DeviceContext* c) noexcept {
        if(!c || open_) return;
        Ptr<ID3D11Device> d;c->GetDevice(&d);
        if(d.Get()!=device_) {reset();device_=d.Get();}
        if(broken_) return;
        collect(c);
        const auto s=std::find_if(sets_.begin(),sets_.end(),[](const Set& x){return !x.out;});
        if(s==sets_.end()) {cardLedger.miss();return;}
        if(!make(d.Get(),D3D11_QUERY_TIMESTAMP_DISJOINT,s->clock) || !make(d.Get(),D3D11_QUERY_TIMESTAMP,s->from) ||
           !make(d.Get(),D3D11_QUERY_TIMESTAMP,s->to)) {broken_=true;return;}
        s->issued=now();
        c->Begin(s->clock.Get());c->End(s->from.Get());
        open_=&*s;ctx_=c;
    }
    void end() noexcept {
        if(!open_) return;
        ctx_->End(open_->to.Get());ctx_->End(open_->clock.Get());
        open_->out=true;open_=nullptr;ctx_=nullptr;
    }
};

} // namespace vr
