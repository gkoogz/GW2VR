#pragma once

namespace vr::hud {
// Each item is a complete, already claimed horizontal run. The parent
// interval includes the two neighbours we tested at the ends of its run.
struct FloodSpan {
    int l,r,y;
    int parentL,parentR,parentY;
};

// Eight-connected component. painted(x,y) includes the caller's unclaimed
// test. visit(l,r,y) must claim [l,r) immediately and leave all other cells
// unchanged. Keep the stack (e.g. std::vector<FloodSpan>) across components.
template<class S,class Painted,class Visit>
void flood(int x,int y,int width,int height,S& stack,Painted&& painted,Visit&& visit) {
    stack.clear();
    if(x<0 || y<0 || x>=width || y>=height || !painted(x,y))return;

    const auto claim=[&](int seed,int row,int parentL,int parentR,int parentY) {
        int l=seed,r=seed+1;
        while(l && painted(l-1,row))--l;
        while(r<width && painted(r,row))++r;
        visit(l,r,row);
        stack.push_back(FloodSpan{l,r,row,parentL,parentR,parentY});
        return r;
    };
    claim(x,y,0,0,-1);
    while(!stack.empty()) {
        const auto span=stack.back(); // discovering more runs can reallocate
        stack.pop_back();
        // Expand by one cell on each side so corner contacts also join.
        const int left=span.l-(span.l>0),right=span.r+(span.r<width);
        const auto scan=[&](int row,int begin,int end) {
            for(int i=begin;i<end;) {
                if(!painted(i,row)){++i;continue;}
                const int r=claim(i,row,left,right,span.y);
                if(r>=end)break;
                i=r+1; // claim already tested the first gap
            }
        };
        const auto adjacent=[&](int row) {
            if(row==span.parentY) {
                // A longer child can reach another component of this row
                // around either end of its parent. Skip only the known run.
                scan(row,left,span.parentL);
                scan(row,span.parentR,right);
            } else scan(row,left,right);
        };
        if(span.y)adjacent(span.y-1);
        if(span.y+1<height)adjacent(span.y+1);
    }
}
} // namespace vr::hud
