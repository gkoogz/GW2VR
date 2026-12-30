// Verification only. All six views are integer views of the stored bits.
// Untouched blocks clear sums but may leave the other two proof lanes stale.
Texture2D<uint4> stockInk : register(t0);
Texture2D<uint4> trialInk : register(t1);
Texture2D<uint> stockCells : register(t2);
Texture2D<uint> trialCells : register(t3);
Texture2D<uint4> stockProof : register(t4);
Texture2D<uint4> trialProof : register(t5);
Texture2D<uint> markedCells : register(t6);
RWBuffer<uint> counters : register(u0);

groupshared uint4 differences[64];
groupshared uint4 checkedCounts[64];
groupshared uint2 exposure[64];
groupshared uint4 content[64];

[numthreads(8,8,1)]
void csHudProof(uint3 id:SV_DispatchThreadID,uint lane:SV_GroupIndex) {
    uint iw,ih,gw,gh,pw,ph;
    stockInk.GetDimensions(iw,ih);
    stockCells.GetDimensions(gw,gh);
    stockProof.GetDimensions(pw,ph);
    uint4 bad=0,seen=0;
    uint2 used=0;
    uint4 live=0;
    uint2 p=id.xy;
    // A thread owns one 4x4 block in each strip, including any short
    // final strip. Strips here divide the entire atlas, with no padding.
    if(p.x<gw && p.y<ph && pw==3*gw && ph>0) {
        [loop] for(uint layer=p.y*4;layer<ih;layer+=4*ph) {
            [unroll] for(uint dy=0;dy<4;++dy)
            [unroll] for(uint dx=0;dx<4;++dx) {
                uint2 at=uint2(p.x*4+dx,layer+dy);
                if(at.x<iw && at.y<ih) {
                    int3 addr=int3(at,0);
                    uint4 color=stockInk.Load(addr);
                    bad.x+=any(color!=trialInk.Load(addr))?1u:0u;
                    used.x+=any(color!=0u)?1u:0u;
                    ++seen.x;
                }
            }
        }
        [loop] for(uint y=p.y;y<gh;y+=ph) {
            int3 addr=int3(p.x,y,0);
            bad.y+=stockCells.Load(addr)!=trialCells.Load(addr)?1u:0u;
            ++seen.y;
        }
        uint4 a=stockProof.Load(int3(p,0)),b=trialProof.Load(int3(p,0));
        bad.z=any(a!=b)?1u:0u;
        seen.z=1;
        // HudExtract.recall consults the means only for a count >= 1.
        // Compare both if either input is valid. Do not round-trip bits.
        if(f16tof32(a.w)>=1.0 || f16tof32(b.w)>=1.0) {
            bad.w=1;
            [unroll] for(uint k=1;k<=2;++k) {
                int3 adj=int3(p.x+k*gw,p.y,0);
                bad.z+=any(stockProof.Load(adj)!=trialProof.Load(adj))?1u:0u;
                ++seen.z;
            }
        }
        seen.w=1;
        uint meta=gh>ph?stockCells.Load(int3(p.x,p.y+ph,0)):0u;
        live.y=(meta&0x03e00000u)!=0u?1u:0u; // window pixels
        live.z=(meta&0xffffu)!=0u?1u:0u;     // exact name occupancy
        live.w=(meta>>26)!=0u?1u:0u;         // dimmer or transmission
        uint mw,mh;
        markedCells.GetDimensions(mw,mh);
        if(mw==gw && mh==gh) {
            uint mark=markedCells.Load(int3(p,0));
            uint cell=trialCells.Load(int3(p,0));
            uint stats=gh>ph?trialCells.Load(int3(p.x,p.y+ph,0)):0u;
            bool skip=mark==0xffffffffu;
            used.y=skip?1u:0u;
            live.x=(skip?((cell&0x1fff0000u)!=0u || stats!=0u):mark!=cell)?1u:0u;
        }
    }
    differences[lane]=bad;
    checkedCounts[lane]=seen;
    exposure[lane]=used;
    content[lane]=live;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint step=32;step>0;step>>=1) {
        if(lane<step) {
            differences[lane]+=differences[lane+step];
            checkedCounts[lane]+=checkedCounts[lane+step];
            exposure[lane]+=exposure[lane+step];
            content[lane]+=content[lane+step];
        }
        GroupMemoryBarrierWithGroupSync();
    }
    if(lane==0) {
        InterlockedAdd(counters[0],differences[0].x);
        InterlockedAdd(counters[1],differences[0].y);
        InterlockedAdd(counters[2],differences[0].z);
        InterlockedAdd(counters[3],differences[0].w);
        InterlockedAdd(counters[4],checkedCounts[0].x);
        InterlockedAdd(counters[5],checkedCounts[0].y);
        InterlockedAdd(counters[6],checkedCounts[0].z);
        InterlockedAdd(counters[7],checkedCounts[0].w);
        InterlockedAdd(counters[8],exposure[0].x);
        InterlockedAdd(counters[9],exposure[0].y);
        InterlockedAdd(counters[10],content[0].x);
        InterlockedAdd(counters[11],content[0].y);
        InterlockedAdd(counters[12],content[0].z);
        InterlockedAdd(counters[13],content[0].w);
    }
}
