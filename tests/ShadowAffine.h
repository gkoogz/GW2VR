#pragma once
#include "SurfaceMesh.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vr::shadow {
// Each group is an independent, uniquely paired index stream. A dense
// surface cannot outvote other paired surfaces by supplying more points.
struct Pair { SurfacePoint light,view; };
struct Group { std::vector<Pair> points; };
struct Model {
    double m[3][3]{},origin[3]{},center[3]{};
    SurfacePoint convert(SurfacePoint point) const noexcept {
        const double q[]{point.x-origin[0],point.y-origin[1],point.z-origin[2]};
        auto axis=[&](int i){return float(center[i]+q[0]*m[0][i]+q[1]*m[1][i]+q[2]*m[2][i]);};
        return {axis(0),axis(1),axis(2)};
    }
    // Centering before forming the covariance keeps large map coordinates
    // stable. Normalize the columns before testing for degenerate depth.
    bool fit(const std::vector<Group>& groups,const std::vector<size_t>& used) {
        if(used.empty()) return false;
        *this={};
        for(auto i:used) {
            auto& g=groups[i].points;
            if(g.empty()) return false;
            const double k=1./double(used.size())/double(g.size());
            for(auto& p:g) {
                origin[0]+=k*p.light.x;origin[1]+=k*p.light.y;origin[2]+=k*p.light.z;
                center[0]+=k*p.view.x;center[1]+=k*p.view.y;center[2]+=k*p.view.z;
            }
        }
        double a[3][6]{};
        for(auto i:used) {
            auto& g=groups[i].points;
            const double k=1./double(used.size())/double(g.size());
            for(auto& p:g) {
                const double v[]{p.light.x-origin[0],p.light.y-origin[1],p.light.z-origin[2],
                                 p.view.x-center[0],p.view.y-center[1],p.view.z-center[2]};
                for(int r=0;r<3;++r) for(int c=0;c<6;++c) a[r][c]+=k*v[r]*v[c];
            }
        }
        double scale[3]{};
        for(int i=0;i<3;++i) {
            scale[i]=std::sqrt(a[i][i]);
            if(!(scale[i]>1.e-8 && scale[i]<1.e7)) return false;
        }
        for(int i=0;i<3;++i) for(int j=0;j<6;++j)
            a[i][j]/=scale[i]*(j<3?scale[j]:1.);
        for(int i=0;i<3;++i) {
            int p=i;
            for(int j=i+1;j<3;++j) if(std::abs(a[j][i])>std::abs(a[p][i])) p=j;
            if(!(std::abs(a[p][i])>1.e-6)) return false;
            if(p!=i) std::swap(a[p],a[i]);
            const double scaleRow=a[i][i];
            for(auto& x:a[i]) x/=scaleRow;
            for(int j=0;j<3;++j) if(j!=i) {
                const double t=a[j][i];
                for(int k=0;k<6;++k) a[j][k]-=t*a[i][k];
            }
        }
        double length[3]{};
        for(int i=0;i<3;++i) {
            for(int j=0;j<3;++j) m[i][j]=a[i][j+3]/scale[i];
            length[i]=std::hypot(m[i][0],m[i][1],m[i][2]);
            if(!(length[i]>.0001 && length[i]<1.e5)) return false;
        }
        double det=0;
        for(int i=0;i<3;++i) {
            const auto j=(i+1)%3,k=(i+2)%3;
            det+=m[0][i]*(m[1][j]*m[2][k]-m[1][k]*m[2][j]);
        }
        return std::abs(det)>.25*length[0]*length[1]*length[2];
    }
    double error(const Group& g) const {
        double sum=0;
        for(auto& p:g.points) {
            const auto v=convert(p.light);
            const double d=std::hypot(double(v.x)-p.view.x,double(v.y)-p.view.y,double(v.z)-p.view.z);
            if(!(d<=.24)) return 1e9;
            sum+=d*d;
        }
        return g.points.empty() ? 1e9 : std::sqrt(sum/double(g.points.size()));
    }
};

struct Fit {
    Model model;
    std::vector<size_t> support;
    bool valid{};
    double heldOut{},worst{};
    static Fit solve(const std::vector<Group>& groups) {
        Fit result;
        const size_t n=groups.size();
        if(n<4) return result;
        double best=1.e9;
        auto vote=[&](const std::vector<size_t>& seed) {
            Model t;
            if(!t.fit(groups,seed)) return;
            double loss=0;
            std::vector<size_t> supporters;
            for(size_t i=0;i<n;++i) {
                const auto error=t.error(groups[i]);
                if(error>.08) continue;
                supporters.push_back(i);
                loss+=error;
            }
            if(supporters.size()>result.support.size() ||
               (supporters.size()==result.support.size() && loss<best)) {
                result.support=std::move(supporters); best=loss;
            }
        };
        // Mesh reuse can yield mismatched placements even with the same
        // immutable data. Require out-of-sample agreement between draws.
        uint32_t seed=1234567;
        auto pick=[&] { seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return size_t(seed)%n; };
        for(size_t i=0;i<80;++i) {
            const size_t a=i<n?i:pick(), b=pick(),c=pick();
            if(a==b || b==c || a==c) continue;
            vote({a,b,c});
            if(result.support.size()==n) break;
        }
        if(result.support.size()<4 || result.support.size()*2<=n) return result;
        auto train=result.support;
        const auto test=train.back();
        train.pop_back();
        if(!result.model.fit(groups,train)) return result;
        result.heldOut=result.model.error(groups[test]);
        if(!(result.heldOut<=.08)) return result;
        if(!result.model.fit(groups,result.support)) return result;
        for(auto i:result.support) result.worst=std::max(result.worst,result.model.error(groups[i]));
        result.valid=result.worst<=.08;
        return result;
    }
};
}

