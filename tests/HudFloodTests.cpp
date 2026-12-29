// CPU-only comparison with the original pixel-at-a-time HUD walk.
#include "../src/HudFlood.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
void expect(bool ok,const char* why) {if(!ok)throw std::runtime_error(why);}

struct Grid {
    int w,h,pitch;
    std::vector<uint8_t> cells; // bit 0 painted, bit 1 reserved, bit 2 already claimed
    Grid(int width,int height):w(width),h(height),pitch(width+3),cells(size_t(pitch)*h,1) {}
    size_t at(int x,int y) const {
        expect(x>=0 && x<w && y>=0 && y<h,"Touched a neighbour outside the grid");
        return size_t(y)*pitch+x;
    }
};
struct Part {
    int l,t,r,b,cells{},placed{};
    bool operator==(const Part& p) const {
        return l==p.l && t==p.t && r==p.r && b==p.b && cells==p.cells && placed==p.placed;
    }
};
struct Result {std::vector<int> id;std::vector<Part> parts;};
enum class Mode {Pixels,Seen,Ids};

template<Mode mode>
Result walk(const Grid& g,int seedX=0,int seedY=0) {
    Result out;
    out.id.assign(g.cells.size(),-1);
    std::vector<uint8_t> seen(g.cells.size());
    std::vector<vr::hud::FloodSpan> stack;
    std::vector<std::pair<int,int>> pixels;
    const auto occupied=[&](int x,int y) {
        const auto i=g.at(x,y);
        const bool taken=mode==Mode::Seen ? seen[i]!=0 : out.id[i]>=0;
        return !taken && (g.cells[i]&5)==1;
    };
    const auto component=[&](int x,int y) {
        if(!occupied(x,y))return;
        const int n=int(out.parts.size());
        Part p{x,y,x+1,y+1};
        const auto visit=[&](int l,int r,int row) {
            expect(l<r,"Empty span");
            p.l=std::min(p.l,l);p.r=std::max(p.r,r);
            p.t=std::min(p.t,row);p.b=std::max(p.b,row+1);
            p.cells+=r-l;
            for(int i=l;i<r;++i) {
                const auto k=g.at(i,row);
                expect(occupied(i,row) && out.id[k]<0,"Repeated or unpainted cell");
                seen[k]=1;out.id[k]=n;
                p.placed+=(g.cells[k]>>1)&1;
            }
        };
        if constexpr(mode==Mode::Pixels) {
            visit(x,x+1,y);
            pixels.emplace_back(x,y);
            while(!pixels.empty()) {
                const auto [a,b]=pixels.back();
                pixels.pop_back();
                for(int j=std::max(0,b-1);j<=std::min(g.h-1,b+1);++j)
                    for(int i=std::max(0,a-1);i<=std::min(g.w-1,a+1);++i)if(occupied(i,j)) {
                        visit(i,i+1,j);
                        pixels.emplace_back(i,j);
                    }
            }
        } else {
            vr::hud::flood(x,y,g.w,g.h,stack,occupied,visit);
            expect(stack.empty(),"Walk left work for another component");
            vr::hud::flood(x,y,g.w,g.h,stack,occupied,visit); // re-entry via another plate
        }
        out.parts.push_back(p);
    };
    component(seedX,seedY);
    for(int y=0;y<g.h;++y)for(int x=0;x<g.w;++x)component(x,y);
    return out;
}
void compare(const Grid& g,int x=0,int y=0) {
    const auto ref=walk<Mode::Pixels>(g,x,y);
    const auto check=[&](const Result& r) {
        expect(r.id==ref.id,"Component partition or seed order changed");
        expect(r.parts==ref.parts,"Bounds, cell count or reserved count changed");
    };
    check(walk<Mode::Seen>(g,x,y));
    check(walk<Mode::Ids>(g,x,y));
}
void masks() {
    Grid g(4,4);
    // Includes diagonal-only connections, gaps, holes and split/rejoined rows.
    for(unsigned bits=0;bits<65536;++bits) {
        for(int i=0;i<16;++i)g.cells[g.at(i%4,i/4)]=uint8_t(((bits>>i)&1)|(i&2));
        compare(g,1,2);
    }
}
void larger() {
    uint32_t state=17;
    for(int n=1;n<=96;++n) {
        Grid g(1+n%53,1+n%29);
        for(int y=0;y<g.h;++y)for(int x=0;x<g.w;++x) {
            state=state*1664525u+1013904223u;
            g.cells[g.at(x,y)]=uint8_t(((state>>24)<unsigned(n*255/96)) |
                                      ((state>>16)&2) | (((state>>11)&31)==0?4:0));
        }
        compare(g,g.w/2,g.h/2);
    }
    Grid g(193,137);
    for(int y=0;y<g.h;++y)for(int x=0;x<g.w;++x)
        g.cells[g.at(x,y)]=uint8_t((!((x+y)&1)) | ((x^y)&2));
    compare(g,96,68);
}
void solid(int w,int h) {
    int reads=0,runs=0;
    std::vector<uint8_t> seen(size_t(w)*h);
    std::vector<vr::hud::FloodSpan> stack;
    const auto painted=[&](int x,int y) {
        expect(x>=0 && x<w && y>=0 && y<h,"Invalid seed reached predicate");
        ++reads;
        return !seen[size_t(y)*w+x];
    };
    const auto visit=[&](int l,int r,int y) {
        expect(l==0 && r==w && y>=0 && y<h,"Partial solid row");
        std::fill_n(seen.data()+size_t(y)*w,w,uint8_t(1));
        ++runs;
    };
    vr::hud::flood(-1,0,w,h,stack,painted,visit);
    vr::hud::flood(0,h,w,h,stack,painted,visit);
    vr::hud::flood(w/2,h/2,w,h,stack,painted,visit);
    expect(runs==h && reads==w*h,"Rescanned a solid parent span");
}
} // namespace

int main() try {
    solid(1,1);solid(2048,1);solid(1,2048);solid(481,271);
    masks();
    larger();
    std::puts("PASS: eight-connected HUD components, stable IDs, bounds and reserved counts.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"HUD flood failed: %s\n",e.what());
    return 1;
}
