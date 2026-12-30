#include "RedrawWindow.h"
#include <limits>
#include <cstdio>

int main() {
    const auto grant=[](double at=123.5,double posted=116,float period=12.5f,float gap=18,
                        unsigned ms=5,double due=123.5) {
        return vr::audit::BuildMargin::until(at,100,due,posted,period,gap,ms);
    };
    if(grant()!=128.5 || grant(128.49)!=128.5 || grant(128.5) || grant(123.49) ||
       grant(123.5,125) || grant(123.5,100) || grant(123.5,116,8.3f) ||
       grant(123.5,116,12.5f,22.01f) || grant(123.5,116,12.5f,18,0) ||
       grant(123.5,116,12.5f,18,6) || grant(123.5,116,12.5f,18,3)!=126.5 ||
       grant(125.1,116,12.5f,18,5,125.1) || grant(118.5,116,10,18,5,118.5)!=122.5 ||
       grant(std::numeric_limits<double>::quiet_NaN()))return 20;
    using M=vr::audit::BuildMargin;
    if(grant(123.5,116,12.5f,18,7)!=130.5 || grant(130.5,116,12.5f,18,7) ||
       grant(118.5,116,10,18,7,118.5)!=124.1 || grant(123.5,116,12.5f,18,8) ||
       !M::fits(123,128,122,100,106) || M::fits(123,128,122,100,106.01) ||
       M::fits(123,130,123.1,100,105) || M::fits(123,130,121,119,122) ||
       M::fits(123,130,121,120,120) || M::fits(123,130,121,120,119) ||
       M::fits(123,130,121,0,0) || M::fits(601,608,600,100,105) ||
       M::fits(123,130,std::numeric_limits<double>::quiet_NaN(),100,105))return 21;
    vr::audit::RedrawWindow a;
    a.generation=1;a.tracked=true;
    const auto wait=[&](const auto& b,double age=24.,double late=.5f,float period=12.5f,bool building=true) {
        return a.mayHold(b,age,late,period,building);
    };
    if(!wait(a) || wait(a,24.,.5f,12.5f,false) || wait(a,36.) || wait(a,32.,6.25) ||
       wait(a,24.,-1.) || wait(a,20.,0.,3.f) || wait(a,0.))return 1;
    auto b=a;
    b.tracked=false;if(wait(b))return 2;
    b=a;b.generation=2;if(wait(b))return 3;
    b=a;b.desk=.006f;if(wait(b))return 4;
    b.desk=6.2831853f;if(!wait(b))return 5;
    b=a;b.eye.orientation[3]=-1.f;if(!wait(b))return 6;
    b=a;b.eye.orientation[0]=.01f;if(wait(b))return 7;
    b=a;b.eye.position[2]=-.0031f;if(wait(b))return 8;
    b=a;b.feet[0]=.021f;if(wait(b))return 9;
    b=a;b.feet[0]=std::numeric_limits<float>::quiet_NaN();if(wait(b))return 10;
    b=a;b.desk=b.feet[1]=.001f;if(!wait(b))return 11;
    b.eye.orientation[0]=std::numeric_limits<float>::infinity();if(wait(b))return 12;
    puts("PASS: bounded redraw hold invalidates on either head or game motion");
    return 0;
}
