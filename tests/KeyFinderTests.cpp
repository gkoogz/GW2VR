// The keyboard's place from presses and tracked fingertips. The hands are
// made up: noisy, resting on neighbour keys, sometimes missing.
#include "KeyFinder.h"
#include "DeskWindow.h"
#include "RestingPair.h"
#include "Settings.h"
#include <chrono>
#include <cstdio>
#include <random>
#include <stdexcept>
#include <vector>
using namespace vr;
static void expect(bool ok,const char* what) {if(!ok) throw std::runtime_error(what);}
// The two controllers on the keyboard.
static void controllers() {
    std::mt19937 random(7);
    std::normal_distribution<float> tremble(0,.0008f);
    const float head[]{.2f,1.2f,.1f},straight=.7f;
    // A keyboard 45 cm wide, turned 10 degrees from the player's front.
    const float turn=straight+.1745f;
    const KeyFinder::Place at{.0f,.74f,-.35f,turn};
    float ends[2][3];
    for(int k=0;k<2;++k) {
        float x,z;
        KeyFinder::turned(turn,k?.225f:-.225f,0,x,z);
        ends[k][0]=at.x+x;ends[k][1]=at.y+RestingPair::above;ends[k][2]=at.z+z;
    }
    for(const bool swapped:{false,true}) {
        RestingPair pair;
        RestingPair::Found found;
        const auto run=[&](double from,double to,bool seen,float lift,float wander) {
            for(double t=from;t<to;t+=1/90.) {
                float p[2][3];
                for(int k=0;k<2;++k)for(int i=0;i<3;++i)p[k][i]=ends[k!=swapped][i]+tremble(random)+(i==1?lift:0)+wander*float(t-from);
                if(pair.step(t,seen,p[0],p[1],head,straight,found))return true;
            }
            return false;
        };
        expect(!run(0,5,true,0,0),"Nothing happens unasked");
        pair.ask(5);
        expect(!run(5,8,true,0,.05f),"Moving controllers are no keyboard");
        expect(!run(8,11,false,0,0) && !run(11,14,true,.6f,0),"Neither are unseen ones, nor two in the air");
        expect(!run(14,15,true,0,0) && run(15,16,true,0,0),"Two at rest are, after a moment");
        expect(std::abs(found.at.x-at.x)<.002f && std::abs(found.at.y-at.y)<.002f && std::abs(found.at.z-at.z)<.002f,"The place");
        expect(std::abs(found.at.turn-turn)<.01f && std::abs(found.width-.51f)<.005f,"Turn and width, whichever hand lies left");
        expect(!pair.asking() && !run(16,20,true,0,0),"Then it rests");
        pair.ask(20);
        expect(!run(20+RestingPair::patience+1,20+RestingPair::patience+4,true,0,0) && !pair.asking(),"It does not wait for ever");
    }
}
struct Desk {
    std::mt19937 random;
    KeyFinder::Place at;
    float noise{.01f};
    double now{100};
    unsigned worst{}; // microseconds of the slowest solve
    explicit Desk(unsigned seed,KeyFinder::Place place):random(seed),at(place) {}
    float jitter() {return std::normal_distribution<float>(0,noise)(random);}
    void tip(float (&out)[3],float x,float z,float lift) {
        float rx,rz;
        KeyFinder::turned(at.turn,x,z,rx,rz);
        out[0]=at.x+rx+jitter();out[1]=at.y+lift+jitter();out[2]=at.z+rz+jitter();
    }
    // One hand on its home keys. The finger that is meant to press moves to
    // the key, the others follow a little. Returns the fingertips written.
    unsigned hand(float (&out)[KeyFinder::tips][3],unsigned n,const unsigned (&home)[4],unsigned scan,bool presses) {
        float kx=0,kz=0,hx[4],hz[4];
        KeyFinder::key(scan,kx,kz);
        unsigned finger=0;
        for(unsigned i=0;i<4;++i) {
            // Left shift is not in the table. It is below and left of A.
            if(!KeyFinder::key(home[i],hx[i],hz[i])) {KeyFinder::key(0x1e,hx[i],hz[i]);hx[i]-=.02f;hz[i]+=.019f;}
            if(std::abs(hx[i]-kx)<std::abs(hx[finger]-kx))finger=i;
        }
        const float dx=presses?kx-hx[finger]:0,dz=presses?kz-hz[finger]:0;
        for(unsigned i=0;i<4;++i) {
            const bool down=presses && i==finger;
            tip(out[n++],hx[i]+(down?1.f:.3f)*dx,hz[i]+(down?1.f:.3f)*dz,down?0:.006f);
        }
        tip(out[n++],hx[3]+.02f,hz[3]+.04f,0); // thumb
        return n;
    }
    enum class Right {Keys,Mouse,Gone};
    void press(KeyFinder& f,unsigned scan,Right right,float missing=0) {
        float tips[KeyFinder::tips][3]{};
        unsigned n=0,l=0;
        constexpr unsigned wasd[]{0x2a,0x1e,0x11,0x20},left[]{0x1e,0x1f,0x20,0x21},rest[]{0x24,0x25,0x26,0x27};
        float x,z;
        KeyFinder::key(scan,x,z);
        const bool lost=std::uniform_real_distribution<float>(0,1)(random)<missing;
        const bool onLeft=x<-.015f;
        if(right==Right::Keys) {
            if(!(lost && onLeft))l=n=hand(tips,n,left,scan,onLeft);
            if(!(lost && !onLeft))n=hand(tips,n,rest,scan,!onLeft);
        } else {
            // Little finger near shift, then A, W and D.
            if(!lost)l=n=hand(tips,n,wasd,scan,true);
            if(right==Right::Mouse)for(unsigned i=0;i<5;++i)tip(tips[n++],.33f+.02f*i,.02f,.01f);
        }
        f.add(scan,tips,l,n-l);
        now+=.4;
        const auto from=std::chrono::steady_clock::now();
        f.step(now,0);
        worst=std::max(worst,unsigned(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now()-from).count()));
    }
    unsigned any(const std::vector<unsigned>& keys) {return keys[random()%keys.size()];}
    float off(const KeyFinder& f) const {
        const auto& p=f.place();
        return std::hypot(p.x-at.x,p.y-at.y,p.z-at.z);
    }
};
int main() try {
    controllers();
    const std::vector<unsigned> walk{0x11,0x1e,0x1f,0x20};
    std::vector<unsigned> all;
    for(unsigned k=0x02;k<0x0c;++k)all.push_back(k);
    for(unsigned k=0x10;k<0x1a;++k)all.push_back(k);
    for(unsigned k=0x1e;k<0x27;++k)all.push_back(k);
    for(unsigned k=0x2c;k<0x36;++k)all.push_back(k);
    using Right=Desk::Right;
    unsigned slowest=0;
    float x,z;
    expect(!KeyFinder::key(0x39,x,z) && !KeyFinder::key(0x48,x,z) && KeyFinder::key(0x11,x,z),"Key table");
    float walkWorst=0,typeWorst=0,turnWorst=0;
    unsigned walkFound=0,typeFound=0,wrong=0,followed=0,chance=0;
    constexpr unsigned runs=60;
    for(unsigned seed=0;seed<runs;++seed) {
        const KeyFinder::Place at{.1f,-.45f,-.4f,0};
        // Walking only, the other hand on the mouse.
        Desk a(seed,at);
        KeyFinder f;
        for(unsigned i=0;i<80;++i)a.press(f,a.any(walk),Right::Mouse,.1f);
        if(f.found()) {++walkFound;walkWorst=std::max(walkWorst,a.off(f));wrong+=a.off(f)>.035f;}
        // Typing on all rows with a turned keyboard and hands that vanish.
        Desk b(seed+1000,{-.05f,-.5f,-.45f,(int(seed%7)-3)*.1f});
        KeyFinder g;
        for(unsigned i=0;i<80;++i)b.press(g,b.any(all),Right::Keys,.15f);
        if(g.found()) {
            ++typeFound;typeWorst=std::max(typeWorst,b.off(g));wrong+=b.off(g)>.035f;
            turnWorst=std::max(turnWorst,std::abs(g.place().turn-b.at.turn));
        }
        // The keyboard is pushed away in the middle of the game.
        if(f.found()) {
            const auto before=f.report().fits;
            a.at.x+=.12f;a.at.z+=.06f;
            for(unsigned i=0;i<60;++i)a.press(f,a.any(walk),Right::Mouse,.1f);
            const bool again=f.report().fits>before && a.off(f)<.04f;
            if(!again)std::printf("Seed %u. Fits %u then %u, inliers %u, off %.1f mm, turn %.1f degrees.\n",seed,before,
                                  f.report().fits,f.report().inliers,1000*a.off(f),57.3f*f.place().turn);
            followed+=again;
        }
        slowest=std::max({slowest,a.worst,b.worst});
        // Hands that have nothing to do with the keys prove nothing.
        Desk c(seed+2000,at);
        KeyFinder h;
        for(unsigned i=0;i<200;++i) {
            float tips[KeyFinder::tips][3];
            for(auto& t:tips)c.tip(t,std::uniform_real_distribution<float>(-.2f,.2f)(c.random),
                                    std::uniform_real_distribution<float>(-.08f,.08f)(c.random),0);
            h.add(c.any(all),tips,5,5);
            h.step(c.now+=.4,0);
        }
        chance+=h.found();
    }
    std::printf("Walking found %u of %u, worst %.1f mm. Typing found %u, worst %.1f mm, %.1f degrees. Followed %u. Slowest solve %u us.\n",
                walkFound,runs,1000*walkWorst,typeFound,1000*typeWorst,57.3f*turnWorst,followed,slowest);
    expect(walkFound>=runs*95/100 && typeFound>=runs*95/100 && !wrong,"Keyboard not found or misplaced");
    std::printf("Found by chance %u.\n",chance);
    expect(!chance,"Found a keyboard in random hands");
    expect(followed>=runs*95/100,"Moved keyboard not found again");
    KeyFinder none;
    const float empty[KeyFinder::tips][3]{};
    for(unsigned i=0;i<100;++i) {none.add(walk[i%4],empty,0,0);expect(!none.step(i,0) && !none.found(),"Found without hands");}
    // The window turns with the keyboard and is unchanged without a turn.
    Eye eye;
    eye.orientation[0]=-std::sin(.4f);eye.orientation[3]=std::cos(.4f);
    eye.left=eye.down=-1;eye.right=eye.up=1;
    DeskWindow::Place place;
    DeskWindow::Constants c{};
    expect(DeskWindow::opening(eye,1,place,c) && c.turn[0]==1 && c.turn[1]==0,"No turn by default");
    unsigned changed=0;
    DeskWindow::Constants t{};
    place.turn=.5f;
    expect(DeskWindow::opening(eye,1,place,t),"Turned opening");
    for(unsigned i=0;i<4096;++i) {
        const float u=(i%64+.5f)/64,v=(i/64+.5f)/64;
        changed+=DeskWindow::open(c,u,v)!=DeskWindow::open(t,u,v);
    }
    expect(changed>20,"Turn has no effect");
    const auto file=std::filesystem::temp_directory_path()/L"gw2vr-keyfinder-test.ini";
    Settings s;
    expect(!s.keyboardAuto,"Must be off by default");
    s.keyboardAuto=true;s.keyboardPlace.turn=.3f;
    expect(s.write(file),"Write settings");
    const auto r=Settings::read(file);
    std::error_code ignored;
    std::filesystem::remove(file,ignored);
    expect(r.keyboardAuto && r.keyboardPlace.turn==.3f && r.unknown.empty(),"Settings round trip");
    std::puts("PASS: keyboard found from presses and hands.");
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
