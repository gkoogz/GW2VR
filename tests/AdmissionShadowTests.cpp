// c++ -std=c++17 AdmissionShadowTests.cpp   (no Windows, D3D or game required)
#include "AdmissionShadow.h"
#include <cstdio>

int main() {
    using vr::audit::AdmissionShadow;
    using Q=vr::audit::AdmissionSample;
    AdmissionShadow shadow;
    auto sample=[&](unsigned run,uint64_t before){
        return shadow.sample(run,before,102.255,42,41,40,Q::Ordinary|Q::Due|Q::Waiting|Q::Overlap);
    };
    if(sample(1,0).run || shadow.close(1))return 1;
    shadow.arm(1);
    const auto start=shadow.read();
    if(sample(2,start).run || sample(1,start).adopted)return 2;
    shadow.adopt(1,41);
    if(!(sample(1,start).flags&Q::Raced))return 3;
    const auto a=sample(1,shadow.read());
    if(a.atUs!=102255 || a.run!=1 || a.adopted!=41 || a.captured!=42 ||
       a.imported!=41 || a.consumed!=40 || a.flags!=31)return 4;
    shadow.adopt(0,1);
    shadow.adopt(1,0);
    if(sample(1,shadow.read()).adopted!=41)return 5;
    const auto old=shadow.read();
    if(!shadow.close(1) || shadow.read() || shadow.close(1))return 6;
    shadow.arm(2);
    shadow.adopt(1,99);
    if(sample(2,shadow.read()).adopted || sample(2,old).run)return 7;
    shadow.adopt(2,9);
    if(sample(2,shadow.read()).adopted!=9 || !shadow.close(2))return 8;
    std::puts("Admission observer lifecycle OK");
}
