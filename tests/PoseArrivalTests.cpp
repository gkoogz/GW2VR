#include "PoseArrival.h"
#include <cstdio>
#include <limits>
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"failed at %d: %s\n",__LINE__,#x);return 1;} } while(0)
int main() {
    vr::PoseArrival a;
    a.snap(100.);
    a.pair(120.);
    a.adopt(130.,150.,140.,30.);
    CHECK(a.credit()==0 && a.value(150.)==100.);
    CHECK(a.value(165.)==115. && a.value(180.)==130.);
    a.pair(165.);
    // Finish of preceding pose, rather than publication, limits the credit.
    a.adopt(160.,190.,170.,30.);
    CHECK(a.credit()==10. && a.start()==180.);
    CHECK(std::abs(a.value(190.)-140.)<.001);
    a.pair(190.);
    // There is no idle time to reclaim during a blend.
    a.adopt(180.,205.,200.,30.);
    CHECK(a.credit()==0 && std::abs(a.value(205.)-155.)<.001);
    a.pair(241.);
    a.adopt(210.,250.,224.,30.);
    CHECK(a.credit()==9. && a.start()==241.);
    a.pair(262.);
    a.adopt(240.,310.,298.,30.);
    CHECK(a.credit()==12.);
    CHECK(a.value(390.)==240.);
    a.pair(310.);
    a.adopt(280.,446.,434.,30.);
    CHECK(a.credit()==0);
    a.pair(470.);
    a.adopt(310.,512.,std::numeric_limits<double>::quiet_NaN(),30.);
    CHECK(a.credit()==0);
    a.pair(542.);
    a.adopt(361.,592.,543.,30.);
    CHECK(a.credit()==33. && a.value(592.)<=361.);
    a.snap(500.);
    CHECK(a.credit()==0 && a.value(540.)==500.);
    return 0;
}
