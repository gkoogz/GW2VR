// Only the deliberate defer writes. Every terminal discard keeps the
// cleared D16 zero, and a completed pixel still writes D16 one.
R"hlsl(        [branch]
        if(needsEstimate && then.a<=0) {
            // Alpha is a finite, nonnegative support area. Unmatched
            // pixels need only the binary missing fraction. Carry the
            // independent bit in the sign position of either encoding.
            uint tag=matched ? (asuint(samples.a)&0x7fffffffu) : (0x7f800000u | (missing>0?1u:0u));
            savedTap[at]=uint4(asuint(samples.rgb),tag | (independent?0u:0x80000000u));
            why=21845u;
            return 0;
        }
)hlsl"
