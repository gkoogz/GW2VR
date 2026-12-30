#pragma once
#include "LiveSwitch.h"
#ifdef GW2VR_TEST_COPY_TIME
#include "../tests/CopyTimeline.h"
#endif
#include <d3d11.h>
#include <dxgi.h>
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
// waits for its commands counts as the game's, and work of the game inside such
// a gap of our eyes counts as ours. So neither share is a bound. And a pair
// whose times never came back would count as the game's: with more than one in
// twenty missing there is no share to tell.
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
    bool plain{};                     // the game as one total, see GamePicture.h
    unsigned missed{},missedPairs{};  // of the game, of our eyes: all queries were still out
    // Between the end of a pair and the start of the next one, ms per pair: the
    // next was not handed over yet, or it was and the card did not begin it.
    // The middle one of the window, since one stall outweighs a hundred others in
    // a mean, and the longest. A pause of more than a quarter of a second is no
    // gap between two pairs: a map, a loading screen, pictures without a stamp.
    float idle{},held{},longestIdle{},longestHeld{};
    unsigned gaps{},pauses{};
    // In the late order the image of the headset is taken after the world of an
    // eye. What the card waits for it, both eyes of a pair together.
    float image{},longestImage{};
    unsigned images{};
    // How far ahead of the moment xrWaitFrame let us go the display time lies
    // that it gave us: the middle one and nine in ten, ms, and one refresh.
    float ahead{},aheadLow{},aheadHigh{},period{};
    unsigned told{};
    enum Order:unsigned {None,Early,Late,Mixed};
    unsigned order{None};
    bool clocks{};                    // the card's and the processor's could be told apart for that
    bool shared{};                    // both devices use one clock, otherwise there is no share to tell
    bool complete() const noexcept {return pairs && 20*missedPairs<=pairs+missedPairs;}
    int describe(char* out,size_t size,unsigned serial) const noexcept {
        int n=std::snprintf(out,size,"Card %u.",serial);
        const auto add=[&](const char* form,auto... v) {if(n>0 && n<int(size)-1) n+=std::snprintf(out+n,size-n,form,v...);};
        // Never a number that somebody could take for one.
        if(!complete()) add(pairs?" No shares: too many eye pairs not measured.":" No shares: no eye pair measured.");
        else if(pictures>1 && !shared) add(" No shares: the clocks differ.");
        else if(pictures>1) {
            add(" Of each second the game %.0f ms, eyes %.0f, neither %.0f, over %.1f s.",game,eyes,neither,seconds);
            if(plain) add(" Game pictures %u at %.2f ms, longest %.2f, from the first shadow to the end of the interface, our copies for new worlds included.",pictures,picture,longest);
            else add(" Game pictures %u at %.2f ms, longest %.2f. Taken as a world %u at %.2f, full %u at %.2f, spared %u at %.2f.",
                pictures,picture,longest,count[World],each[World],count[Full],each[Full],count[Spare],each[Spare]);
            if(split) for(unsigned i=0;i<parts;++i) add("%s %s %.2f",i?",":" Parts, ms:",names[i],part[i]);
            if(split) add(".");
        } else add(" Of each second the eyes %.0f ms, over %.1f s.",eyes,seconds);
        if(order==Mixed) add(" Order changed, nothing to tell between two pairs.");
        else if(complete()) {
            add(order==Late?" Order late.":" Order early.");
            if(!gaps) add(" Between two pairs: nothing to tell, no common clock or no two in a row.");
            else if(!clocks) add(" Between two pairs: the clocks do not fit.");
            else add(" Between two pairs, middle and longest of %u, the card waited for us %.2f / %.1f ms, was busy elsewhere or held back %.2f / %.1f ms. Pauses left out %u.",
                gaps,idle,longestIdle,held,longestHeld,pauses);
            if(images) add(" Held at the headset image %.2f / %.1f ms.",image,longestImage);
        }
        if(told && period>0) add(" Display time told %.1f ms ahead (%.1f to %.1f), %.2f refreshes of %.2f ms.",ahead,aheadLow,aheadHigh,ahead/period,period);
        add(" Not measured %u game pictures, %u of %u eye pairs.",missed,missedPairs,pairs+missedPairs);
        return n;
    }
};
class CardLedger {
public:
    struct Span {
        double from{},to{};   // ms on the clock of the card
        // On the clock of the processor: `from` was asked for, the first of it was
        // handed to the card, the result was seen. And the way to the card's clock.
        double issued{},handed{},seen{},shift{};
        unsigned number{};    // one after the other on one device
        bool plain{};         // a picture of the game without its kind and parts
        bool late{};          // the order of this pair, see CardShare::image
        double image{-1};     // ms at the headset's image, below 0 if not stamped
        const void* device{};
        unsigned kind{CardShare::Full},marks{};
        std::array<double,CardShare::parts> mark{}; // the end of each part, 0 if it did not occur
    };
private:
    static constexpr size_t most=2048;
    std::mutex lock_;
    std::vector<Span> game_,eyes_;
    std::vector<float> ahead_;
    float period_{};
    unsigned missed_[2]{};
    // The shortest way from asking to the card so far, for each device. It is
    // short only while the card is not behind, so keep it over the windows.
    // The same card gives every device one clock. If it doesn't, the two are
    // off by far more than any wait for the card.
    double least_[2]{1e300,1e300};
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
    // What was between the end of one pair and the start of the next.
    static void gaps(const std::vector<Span>& s,CardShare& out) {
        std::vector<float> idle,held,image;
        unsigned odd=0;
        for(const auto& e:s) {
            const unsigned now=e.late?CardShare::Late:CardShare::Early;
            out.order=out.order==CardShare::None || out.order==now ? now : unsigned(CardShare::Mixed);
            if(e.image>=0) image.push_back(float(e.image));
        }
        if(out.order==CardShare::Mixed) return;
        for(size_t i=1;i<s.size();++i) {
            const auto &a=s[i-1],&b=s[i];
            if(a.device!=b.device || b.number!=a.number+1 || !b.shift) continue;
            if(b.issued-a.issued>250) {++out.pauses;continue;}
            // The card can't begin before it was asked to, nor end after that was
            // seen. More than a slip of a third of a millisecond: wrong clocks.
            odd+=b.from<b.issued+b.shift-.3 || b.to>b.seen+b.shift+.3;
            const double given=b.handed+b.shift;
            idle.push_back(float(std::max(0.,std::min(given,b.from)-a.to)));
            held.push_back(float(std::max(0.,b.from-std::max(a.to,given))));
            ++out.gaps;
        }
        if(!out.gaps) return;
        const auto middle=[](std::vector<float>& v,float& most) {
            most=*std::max_element(v.begin(),v.end());
            std::nth_element(v.begin(),v.begin()+ptrdiff_t(v.size()/2),v.end());
            return v[v.size()/2];
        };
        out.images=unsigned(image.size());
        if(out.images) out.image=middle(image,out.longestImage);
        out.idle=middle(idle,out.longestIdle);out.held=middle(held,out.longestHeld);
        out.clocks=50*odd<=out.gaps;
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
        try {if(to.size()<most) to.push_back(s);else ++missed_[eyes];} catch(...) {++missed_[eyes];}
    }
    // From OpenXR alone, so it says the same of every headset.
    void display(double ahead,double period) noexcept {
        if(!(ahead>0 && ahead<2000) || !(period>0 && period<200)) return;
        const std::lock_guard hold(lock_);
        try {if(ahead_.size()<most) ahead_.push_back(float(ahead));period_=float(period);} catch(...) {}
    }
    // The same from OpenXR's own times in nanoseconds: when the picture is to be
    // shown, and the moment now. A headset software that gives no time, a zero
    // or one that is over gives no value.
    void display(int64_t shown,int64_t now,int64_t period) noexcept {
        if(shown>0 && now>0 && shown>now) display(double(shown-now)*1.e-6,double(period)*1.e-6);
    }
    void miss(bool eyes=false) noexcept {const std::lock_guard hold(lock_);++missed_[eyes];}
    void clear() noexcept {
        const std::lock_guard hold(lock_);
        game_.clear();eyes_.clear();ahead_.clear();missed_[0]=missed_[1]=0;least_[0]=least_[1]=1e300;
    }
    CardShare take() {
        std::vector<Span> game,eyes;
        std::vector<float> ahead;
        CardShare out;
        {
            const std::lock_guard hold(lock_);
            game.swap(game_);eyes.swap(eyes_);ahead.swap(ahead_);out.period=period_;
            out.missed=missed_[0];out.missedPairs=missed_[1];missed_[0]=missed_[1]=0;
            least_[0]=std::min(least_[0],offset(game));least_[1]=std::min(least_[1],offset(eyes));
            out.shared=!eyes.empty() && std::abs(least_[0]-least_[1])<250;
        }
        out.pictures=unsigned(game.size());out.pairs=unsigned(eyes.size());
        if(!ahead.empty()) {
            std::sort(ahead.begin(),ahead.end());
            const auto at=[&](double share){return ahead[size_t(share*double(ahead.size()-1)+.5)];};
            out.told=unsigned(ahead.size());out.ahead=at(.5);out.aheadLow=at(.05);out.aheadHigh=at(.95);
        }
        gaps(eyes,out);
        if(game.size()<2) {
            // Outside the test rig nobody stamps the game's pictures.
            join(eyes);
            if(eyes.size()>1) {
                const double lo=eyes.front().from,hi=eyes.back().to;
                out.seconds=float((hi-lo)/1000);out.eyes=float(covered(eyes,lo,hi)*1000/(hi-lo));
            }
            return out;
        }
        join(eyes);
        std::sort(game.begin(),game.end(),[](const Span& a,const Span& b){return a.from<b.from;});
        if(!out.shared) eyes.clear();
        double sum=0,kind[CardShare::kinds]{},inside=0,last=game.front().from;
        // Only while both were heard of, or the edge would look like idle time.
        const double lo=eyes.empty()?game.front().from:std::max(game.front().from,eyes.front().from);
        const double hi=eyes.empty()?game.back().to:std::min(game.back().to,eyes.back().to);
        for(const auto& g:game) {
            const double own=g.to-g.from-covered(eyes,g.from,g.to);
            out.plain|=g.plain;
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

// The clock of the card and the one of the processor at the same instant. They
// drift apart by some tenths of a millisecond in a minute, so ask again.
class CardClock {
    using Open=LONG(WINAPI*)(void*);
    struct OpenLuid {LUID luid;UINT adapter;};
#pragma pack(push,4) // as Windows lays it out, without the gap before the first long number
    struct Calibration {UINT adapter,node,physical;UINT64 frequency,card,processor;};
#pragma pack(pop)
    Open ask_{},close_{};
    UINT adapter_{};
    double shift_{};
    unsigned calls_{};
public:
    CardClock()=default;
    CardClock(const CardClock&)=delete;
    CardClock& operator=(const CardClock&)=delete;
    ~CardClock() {detach();}
    void detach() noexcept {
        if(adapter_ && close_) close_(&adapter_);
        adapter_=0;shift_=0;calls_=0;
    }
    void attach(ID3D11Device* device) noexcept {
        detach();
        const auto gdi=GetModuleHandleW(L"gdi32.dll");
        if(!gdi || !device) return;
        const auto open=reinterpret_cast<Open>(reinterpret_cast<void*>(GetProcAddress(gdi,"D3DKMTOpenAdapterFromLuid")));
        ask_=reinterpret_cast<Open>(reinterpret_cast<void*>(GetProcAddress(gdi,"D3DKMTQueryClockCalibration")));
        close_=reinterpret_cast<Open>(reinterpret_cast<void*>(GetProcAddress(gdi,"D3DKMTCloseAdapter")));
        Microsoft::WRL::ComPtr<IDXGIDevice> dxgi;
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        DXGI_ADAPTER_DESC d{};
        if(!open || !ask_ || !close_ || FAILED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) || FAILED(dxgi->GetAdapter(&adapter)) ||
           FAILED(adapter->GetDesc(&d))) return;
        OpenLuid o{d.AdapterLuid,0};
        if(open(&o)>=0) adapter_=o.adapter;
    }
    // Card minus processor in ms, 0 if nobody can tell.
    double shift() noexcept {
        if(adapter_ && calls_++%32==0) {
            Calibration k{adapter_,0,0,0,0,0};
            LARGE_INTEGER f;QueryPerformanceFrequency(&f);
            shift_=ask_(&k)>=0 && k.frequency && k.processor ?
                CardLedger::ms(k.card,k.frequency)-CardLedger::ms(k.processor,uint64_t(f.QuadPart)) : 0;
        }
        return shift_;
    }
};

// Start and end of one stretch of work on one device, again and again. Results
// are looked at when the next one begins. It never waits and never flushes: if
// all sets are still out, that stretch is not measured.
class CardStamps {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Set {
        Ptr<ID3D11Query> clock,from,to;
        std::array<Ptr<ID3D11Query>,4> image; // before and after, for two eyes
        unsigned images{};
        bool late{};
        double issued{},handed{},shift{};
        unsigned number{};
        bool out{};
#ifdef GW2VR_TEST_COPY_TIME
        unsigned run{};
        audit::CopyFrame frame;
        audit::CopyIssue issue;
#endif
    };
    std::array<Set,32> sets_; // a third of a second at 90 pairs, the card can be that far behind
    ID3D11Device* device_{}; // to compare only, the queries hold it
    Set* open_{};
    ID3D11DeviceContext* ctx_{};
    CardClock clock_;
    unsigned number_{};
    const bool eyes_;
    bool broken_{};
    inline static thread_local CardStamps* current_{};
public:
    static double now() noexcept {
        LARGE_INTEGER t,f;QueryPerformanceCounter(&t);QueryPerformanceFrequency(&f);
        return 1000.*double(t.QuadPart)/double(f.QuadPart);
    }
private:
    void stamp(unsigned odd) noexcept {
        if(!open_ || open_->images>=open_->image.size() || (open_->images&1)!=odd || !make(device_,D3D11_QUERY_TIMESTAMP,open_->image[open_->images])) return;
        ctx_->End(open_->image[open_->images++].Get());
    }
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
            UINT64 m[4]{};
            for(unsigned i=0;i<s.images && hr==S_OK;++i) hr=c->GetData(s.image[i].Get(),m+i,sizeof m[i],flags);
            if(hr==S_FALSE) continue;
            s.out=false;
            if(hr!=S_OK || f.Disjoint || !f.Frequency || b<=a) {cardLedger.miss(eyes_);continue;}
            CardLedger::Span span;
            span.from=CardLedger::ms(a,f.Frequency);span.to=CardLedger::ms(b,f.Frequency);span.issued=s.issued;
            span.handed=s.handed;span.shift=s.shift;span.seen=now();span.number=s.number;span.device=device_;
            span.late=s.late;span.plain=!eyes_;
#ifdef GW2VR_TEST_COPY_TIME
            audit::copyTimeline.push(s.run,eyes_?channel:0u,s.number,s.issued,span.from,span.to,span.seen,s.frame,s.issue);
#endif
            if(s.images && !(s.images&1)) {
                span.image=0;
                for(unsigned i=0;i+1<s.images;i+=2) if(m[i+1]>m[i]) span.image+=1000.*double(m[i+1]-m[i])/double(f.Frequency);
            }
            cardLedger.add(eyes_,span);
        }
    }
public:
    explicit CardStamps(bool eyes) noexcept:eyes_(eyes) {}
#ifdef GW2VR_TEST_COPY_TIME
    unsigned channel{1}; // 0 game, 1 display, 2 new stereo pair
    void workerKind(unsigned kind) noexcept {if(open_)open_->issue.kind=kind;}
    // The dispatch and the game timestamp must be on the same thread,
    // in the same open command interval and on the same immediate context.
    static void hudDispatch(ID3D11DeviceContext* ctx,unsigned program,unsigned w,unsigned h,
                            unsigned sw,unsigned sh,unsigned flags,bool history,
                            unsigned& run,unsigned& serial) noexcept {
        run=serial=0;
        auto* t=current_;
        if(!t || t->eyes_ || t->ctx_!=ctx || !t->open_ || !t->open_->run)return;
        auto& s=*t->open_;
        auto& r=s.issue;
        if(++r.hudN!=1)return;
        r.hudProgram=program;r.hudW=w;r.hudH=h;r.hudSceneW=sw;r.hudSceneH=sh;
        r.hudFlags=flags;r.hudHistory=unsigned(history);
        run=s.run;serial=s.number;
    }
    // Of the pair that is open now, to join its stage marks to its row.
    bool identity(unsigned& run,unsigned& pair) const noexcept {
        run=pair=0;
        if(!open_ || channel!=2 || !open_->run)return false;
        run=open_->run;pair=open_->number;
        return true;
    }
    void workerSample() noexcept {
        if(open_ && channel==2)open_->issue.stageSample=1;
    }
    void workerMarks(unsigned n) noexcept {
        if(open_ && channel==2 && open_->issue.stageSample)open_->issue.stageMarks=n;
    }
#endif
    ~CardStamps() {if(current_==this) current_=nullptr;}
    void reset() noexcept {if(current_==this) current_=nullptr;sets_={};open_=nullptr;ctx_=nullptr;device_=nullptr;broken_=false;}
    bool open() const noexcept {return open_!=nullptr;}
    void begin(ID3D11DeviceContext* c) noexcept {
        if(!c || open_ || !switches::cardTime.on()) return;
        Ptr<ID3D11Device> d;c->GetDevice(&d);
        if(d.Get()!=device_) {reset();device_=d.Get();clock_.attach(device_);}
        ++number_;
        if(broken_) return;
        collect(c);
        const auto s=std::find_if(sets_.begin(),sets_.end(),[](const Set& x){return !x.out;});
        if(s==sets_.end()) {cardLedger.miss(eyes_);return;}
        if(!make(d.Get(),D3D11_QUERY_TIMESTAMP_DISJOINT,s->clock) || !make(d.Get(),D3D11_QUERY_TIMESTAMP,s->from) ||
           !make(d.Get(),D3D11_QUERY_TIMESTAMP,s->to)) {broken_=true;return;}
        s->images=0;s->late=lateOrder && lateOrder();
        s->shift=clock_.shift();s->number=number_;s->handed=0;
        s->issued=now();
#ifdef GW2VR_TEST_COPY_TIME
        s->run=audit::copyTimeline.active();
        s->issue={};
        s->issue.limit=audit::copyTimeline.period();
#endif
        c->Begin(s->clock.Get());c->End(s->from.Get());
        open_=&*s;ctx_=c;current_=this;
    }
    // Whether the pair that starts now takes the headset's image last.
    inline static bool (*lateOrder)(){};
    // Around taking it. The first belongs to the world before it and has to be
    // flushed, or both would wait together. Free without an open pair.
    static void beforeImage() noexcept {if(current_) current_->stamp(0);}
    static void afterImage() noexcept {if(current_) current_->stamp(1);}
    // The commands so far went to the card just now. Only the first time counts.
    static void handed() noexcept {
        if(auto* t=current_;t && t->open_ && !t->open_->handed) t->open_->handed=now();
    }
    void end() noexcept {
        if(!open_) return;
        if(!open_->handed) open_->handed=now(); // the caller flushes next
#ifdef GW2VR_TEST_COPY_TIME
        if(!eyes_)open_->frame=audit::copyFrame;
        open_->issue.handed=open_->handed;
        open_->issue.shift=open_->shift;
#endif
        if(current_==this) current_=nullptr;
        ctx_->End(open_->to.Get());ctx_->End(open_->clock.Get());
#ifdef GW2VR_TEST_COPY_TIME
        open_->issue.finished=now();
#endif
        open_->out=true;open_=nullptr;ctx_=nullptr;
    }
};

} // namespace vr
