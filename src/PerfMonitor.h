#pragma once
#include <algorithm>
#include <array>
#include <cstdint>

namespace vr {
struct PerfInput {
    uint64_t pairs{};    // images the headset received
    uint64_t scenes{};   // new worlds shown (True VR)
    uint64_t copied{};   // new game pictures shown (Depth)
    float gpuMs{},displayMs{};
    unsigned ageMs{},world{},eye{}; // sides in pixels
    bool active{},trueVr{},adaptive{};
    bool trueDepth{};
    uint64_t centers{};  // distinct live posts supplied to both display eyes
};
struct PerfView {
    enum class Hint { None, Heavy, GameLimit, TooSharp };
    bool valid{},trueVr{},slow{},gpuOver{};
    float headset{},display{},updates{},game{};
    float gpuMs{},budgetMs{};
    unsigned ageMs{},world{},eye{};
    Hint hint{Hint::None};
    bool trueDepth{};
    float centerHz{};
    unsigned share() const {return eye?unsigned(100.f*world/eye+.5f):0;}
};
// Rates over the last two seconds, refreshed twice a second, so that the
// numbers can be read and the text does not change on every frame.
class PerfMonitor {
    struct Mark {uint64_t at{},pairs{},updates{},posts{},centers{};};
    static constexpr uint64_t stepMs=500;
    std::array<Mark,5> marks_{};
    unsigned count_{};
    uint64_t posts_{};
    bool trueVr_{},trueDepth_{};
    PerfView view_{};
public:
    const PerfView& view() const noexcept {return view_;}
    // One call per finished game frame.
    void sample(uint64_t now,const PerfInput& in) noexcept {
        ++posts_;
        const uint64_t updates=in.trueVr?in.scenes:in.copied;
        const Mark mark{now,in.pairs,updates,posts_,in.centers};
        const auto& last=marks_[count_?count_-1:0];
        if(!in.active || in.trueVr!=trueVr_ || in.trueDepth!=trueDepth_ || !count_ ||
           in.pairs<last.pairs || updates<last.updates || in.centers<last.centers || now<last.at ||
           now-last.at>3000) {
            trueVr_=in.trueVr;
            trueDepth_=in.trueDepth;
            view_={};
            count_=in.active?1:0;
            marks_[0]=mark;
            return;
        }
        if(now-last.at<stepMs) return;
        if(count_==marks_.size()) std::move(marks_.begin()+1,marks_.end(),marks_.begin()),--count_;
        marks_[count_++]=mark;
        if(count_<3) return;
        const auto& from=marks_[0];
        const float seconds=float(now-from.at)*.001f;
        view_.valid=true;
        view_.trueVr=in.trueVr;
        view_.trueDepth=in.trueDepth;
        view_.centerHz=float(mark.centers-from.centers)/seconds;
        view_.headset=float(in.pairs-from.pairs)/seconds;
        view_.updates=float(updates-from.updates)/seconds;
        view_.game=float(posts_-from.posts)/seconds;
        view_.display=in.displayMs>0?1000.f/in.displayMs:0;
        view_.gpuMs=in.gpuMs;view_.budgetMs=in.displayMs;
        view_.ageMs=in.ageMs;view_.world=in.world;view_.eye=in.eye;
        view_.slow=view_.headset<36;
        view_.gpuOver=in.displayMs>0 && in.gpuMs>in.displayMs;
        const bool floor=in.world && in.eye && in.world*100<=in.eye*42;
        view_.hint=view_.gpuOver && floor ? PerfView::Hint::Heavy :
            view_.slow && (view_.gpuOver || !in.adaptive) ? PerfView::Hint::TooSharp :
            view_.game<=32 && in.trueVr ? PerfView::Hint::GameLimit : PerfView::Hint::None;
    }
};
} // namespace vr
