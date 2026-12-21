#pragma once
namespace vr::lab {
// A turn, a mount or a new shader quality can replace hundreds of
// bindings together. Count displayed packets once. Normal exploration
// must never replace a live GPU packet with a full blocking depth fit.
struct LayoutChange {
    unsigned last{},missing{},healthy{};
    bool latched{};
    static bool substantial(unsigned eligible,unsigned unknown) {
        return unknown>=48 && unknown<=eligible && unknown>=eligible/4;
    }
    bool observe(unsigned id,unsigned eligible,unsigned unknown) {
        if(!id || id<=last) return false;
        last=id;
        if(!substantial(eligible,unknown)) {
            missing=0;
            if(eligible>=96 && unknown<=eligible/6) {
                if(healthy<4) ++healthy;
                if(healthy==4) latched=false;
            } else healthy=0;
            return false;
        }
        healthy=0;
        if(latched || ++missing<3) return false;
        latched=true;
        return true;
    }
    void scanning(unsigned id) {
        last=id;
        missing=healthy=0;
        latched=true;
    }
};
// Several short surveys can learn successive groups of new shaders.
// The game keeps rendering with the old validated bindings. No surveys
// overlap, and no background results survive a device or map reset.
struct ProbeSchedule {
    static constexpr unsigned rounds=5;
    unsigned remaining{};
    unsigned long long due{},earliest{};
    // First sightings are sparse when one player joins a busy scene.
    // Expedite a bounded burst without defeating the inter-survey limit.
    void arrival() {
        if(!remaining) {remaining=rounds;due=earliest;}
    }
    void change() {
        if(!remaining) {remaining=rounds;due=0;}
    }
    bool request(unsigned long long now,bool urgent,unsigned missed) const {
        return urgent || (missed && now>=due);
    }
    void started(unsigned long long now) {
        if(remaining) --remaining;
        earliest=now+210;
        due=remaining?earliest:now+3000;
    }
};
struct GeometryStart {
    bool basic{};
    bool recovered{},canRestore{};
    unsigned retried{},reported{},extended{},firstLayer{};
    static constexpr unsigned warmupMs=5000;
    static unsigned timeout(unsigned capture,bool automatic,bool calibrating) {
        if(!automatic || capture<=1 || calibrating) return 20000;
        return capture<=3?warmupMs:1500;
    }
    // A late surface uses extra shader layouts. The builder can still be
    // compiling the very first set while the next capture is already
    // published. Cover both slots exactly once, even on a delayed start.
    bool beginLayer(unsigned capture,unsigned lastPair) {
        if(!allowLayer(capture,lastPair)) return false;
        if(!firstLayer) firstLayer=capture;
        return true;
    }
    bool warmingLayers(unsigned capture) const {
        return firstLayer && !basic && capture>=firstLayer && capture-firstLayer<2;
    }
    unsigned budget(unsigned capture,bool automatic,bool calibrating) const {
        const auto normal=timeout(capture,automatic,calibrating);
        return normal<warmupMs && warmingLayers(capture) ? warmupMs : normal;
    }
    // A ready packet can wait behind one private build while the last
    // pair remains on screen. This is queue pressure only when the IDs
    // form a continuous chain. An old map or an empty survey never fits.
    static bool queued(unsigned capture,bool published,unsigned displayed,
                       unsigned consumed,unsigned imported) {
        if(!published || capture<=3 || !displayed || displayed!=consumed || consumed>=capture) return false;
        return capture-consumed==1 || (capture-consumed==2 && imported==capture-1);
    }
    // Both the GPU fence and the XR consumer use the same one-shot
    // extension. Never wait on the game thread or extend it twice.
    unsigned queueGrace(unsigned capture,unsigned budget,bool pending) {
        if(!pending || budget>=warmupMs || capture==extended) return 0;
        extended=capture;
        return warmupMs-budget;
    }
    // Use the last completed stereo pair within this session. The live
    // display indicator can go to zero on any missed compositor frame.
    bool allowLayer(unsigned capture,unsigned lastPair) const {
        return !basic && capture>3 && lastPair>=2 && lastPair<capture;
    }
    bool recover(bool walking,unsigned capture=4,bool pendingWork=false) {
        if(!walking || basic || recovered) return false;
        canRestore=(capture>0 && capture<=3) || pendingWork;
        recovered=true;extended=firstLayer=0;
        basic=true;reported=retried=0;
        return true;
    }
    // A late fence alone does not implicate a particular rendering pass.
    // Restore only after fresh geometry reaches both eyes. Never loop retries.
    bool restore(unsigned presented) {
        if(!basic || !canRestore || presented<24) return false;
        basic=false;
        return true;
    }
};
}
