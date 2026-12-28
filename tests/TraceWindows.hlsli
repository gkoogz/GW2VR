R"hlsl(
#ifdef TRACE_CENTRES
int2 windowPixel(uint2 id,int side,int2 target) {
    static const float2 pos[4]={TRACE_CENTRES};
    int extent=side/2;
    uint cell=id.x/extent+2*(id.y/extent);
    int2 first=int2(pos[cell]*target*.0001)-extent/2;
    return clamp(clamp(first,1,max(1,target-extent-1))+int2(id%extent),0,target-1);
}
#endif
)hlsl"
