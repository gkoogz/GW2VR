#pragma once

namespace vr {
// Each bit is a small region checked against the CURRENT desktop frame.
// Remember only rejected sites, never permission to start a drag.
class OrbitSites {
    unsigned rejected{},chosen{};
public:
    unsigned choose(unsigned clear) noexcept {
        if(!clear) {chosen=0;return 0;}
        if(!(clear&~rejected)) rejected=0;
        const unsigned fresh=clear&~rejected;
        chosen=fresh&(~fresh+1u);
        return chosen;
    }
    void missed() noexcept {rejected|=chosen;chosen=0;}
    void reset() noexcept {rejected=chosen=0;}
};
}
