// Observe the real time of the source and each stereo pair independently.
// Input is local simulator output only. This program cannot send any input.
#include "CameraTrack.h"
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace {
struct Packet {
    double ms{};
    uint64_t tick{},world{};
    float camera[3]{},front[3]{},feet[3]{},desk{},preview{};
    bool pan{};
    bool read(std::istream& f) {
        return bool(f>>ms>>tick>>world>>camera[0]>>camera[1]>>camera[2]
            >>front[0]>>front[1]>>front[2]>>feet[0]>>feet[1]>>feet[2]>>desk>>preview>>pan);
    }
};
struct Pair {
    double ms{};
    uint64_t tick{},world{},scene{},seq{},source{};
    float raw[3]{},feet[3]{},desk{};
    bool read(std::istream& f) {
        return bool(f>>ms>>tick>>world>>scene>>seq>>source
            >>raw[0]>>raw[1]>>raw[2]>>feet[0]>>feet[1]>>feet[2]>>desk);
    }
};
}
int main(int argc,char** argv) {
    if(argc!=2) {
        std::cerr<<"ReplayMotion <folder with motion-input.tsv and motion-pair.tsv>\n";
        return 1;
    }
    const std::string root=argv[1];
    std::ifstream game(root+"/motion-input.tsv"),display(root+"/motion-pair.tsv");
    std::string header;
    if(!std::getline(game,header) || !std::getline(display,header))return 2;
    vr::CameraTrack track;
    Packet next;
    Pair view;
    bool pending=next.read(game);
    std::ifstream opaque(root+"/motion-step.tsv");
    std::getline(opaque,header);
    double early=0;
    uint64_t world=0;
    float feet[3]{};
    auto readEarly=[&](){return bool(opaque>>early>>world>>feet[0]>>feet[1]>>feet[2]);};
    bool step=readEarly();
    unsigned pairs=0;
    std::cout<<std::setprecision(13)<<"ms world src recorded x y z yaw newX newY newZ newYaw\n";
    while(view.read(display)) {
        while((pending && next.ms<=view.ms) || (step && early<=view.ms)) {
            if(step && (!pending || early<=next.ms)) {
                // These positions were admitted by the per-world callback
                // at recording time. No opaque camera was persisted.
                track.earlyStep(world,early,feet,feet);
                step=readEarly();
                continue;
            }
            track.record(next.world,next.ms,next.camera,next.desk+next.preview,-1,-1,
                         next.feet,next.tick,next.front,next.pan);
            pending=next.read(game);
        }
        const auto pose=track.at(view.world,view.ms);
        if(!pose.valid || !pose.hasFeet)continue;
        std::cout<<view.ms<<' '<<view.world<<' '<<pose.sourceTick<<' '<<view.source;
        for(float v:view.feet)std::cout<<' '<<v;
        std::cout<<' '<<view.desk;
        for(float v:pose.feet)std::cout<<' '<<v;
        std::cout<<' '<<pose.desk<<'\n';
        ++pairs;
    }
    return !pairs || !display.eof() || (!pending && !game.eof()) ? 3:0;
}
