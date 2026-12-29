#include "RedrawWindow.h"
#include <limits>
#include <cstdio>

int main() {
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
