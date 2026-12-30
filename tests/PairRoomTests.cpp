#define GW2VR_MOTION_AUDIT
#include "PairRoom.h"
#include <limits>

#define CHECK(x) do{if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main() {
    using namespace vr;
    using namespace vr::audit;
    using C=PairRoomTotals;
    PairRoom room;
    C counts;
    Eye a,b;
    b.orientation[3]=-1;
    CHECK(!room.moved(a,b));
    b.position[0]=.0041f;
    CHECK(room.moved(a,b));
    b.position[0]=.0001f;
    b.orientation[1]=.01f;
    b.orientation[3]=-.99995f;
    CHECK(room.moved(a,b));
    room.begin(100,106,118,124,1,12.5f,a,true);
    CHECK(!room.eligible(120,1,12.5f,b));
    room.complete(117);
    CHECK(!room.eligible(117,1,12.5f,b));
    CHECK(!room.eligible(124,1,12.5f,b));
    CHECK(!room.eligible(120,1,12.5f,a));
    CHECK(!room.eligible(120,1,11.1f,b));
    CHECK(!room.eligible(120,2,12.5f,b));
    CHECK(room.eligible(120,1,12.5f,b));
    room.finish(125,1,12.5f,b,true,true,false,counts);
    CHECK(counts.data[C::Total]==25000 && counts.data[C::Submit]==6000);
    CHECK(counts.data[C::Idle]==8000 && counts.data[C::Flight]==11000);
    CHECK(counts.data[C::Room]==6000 && counts.data[C::Tail]==1000 && counts.data[C::Useful]==1);
    CHECK(!counts.data[C::Early]);
    room.finish(121,1,12.5f,b,true,false,true,counts);
    CHECK(counts.data[C::Periods]==2 && counts.data[C::Early]==1);
    CHECK(counts.data[C::Shift]==1 && !counts.data[C::Packet]);
    room.finish(121,1,12.5f,b,false,false,false,counts);
    room.finish(121,2,12.5f,b,true,false,false,counts);
    room.finish(370,1,12.5f,b,true,false,false,counts);
    CHECK(counts.data[C::Periods]==2);
    room.reset();
    CHECK(!room.eligible(120,1,12.5f,b));
    room.begin(100,106,118,124,1,12.5f,a,false);
    room.complete(117);
    CHECK(!room.eligible(120,1,12.5f,b));
    b.position[1]=std::numeric_limits<float>::quiet_NaN();
    CHECK(!room.moved(a,b));
    counts.issue.finish({11,12,12.1,14.2,16.3,16.5,16.51},true);
    counts.issue.finish({10,11,11,12,13,14,15},false);
    counts.issue.finish({10,9,10,11,12,13,14},true);
    counts.issue.finish({10,11,15,12,13,14,15},true);
    counts.issue.finish({10,11,11,12,13,14,1010},false);
    CHECK(counts.issue.times[0][0]==1 && counts.issue.times[1][0]==1);
    CHECK(counts.issue.times[0][PairIssue::Left]==2100);
    CHECK(counts.issue.times[0][PairIssue::Flushed]==10);
    CHECK(counts.issue.times[1][PairIssue::Images]==0);
    counts.prep.finish({5,5,6,6,6.5,7,7,7.25},true);
    counts.prep.finish({5,5,6,6,6.5,0,7,7.25},true);
    counts.prep.finish({5,5,5,5,5,6,6,6},false);
    CHECK(counts.prep.times[0][0]==1 && counts.prep.times[1][0]==1);
    CHECK(counts.prep.times[0][Preparation::Adopt]==1000);
    CHECK(counts.prep.times[0][Preparation::Import]==0);
    CHECK(counts.prep.times[0][Preparation::Animate]==500);
    CHECK(counts.prep.times[1][Preparation::Animate]==1000);
    return 0;
}
