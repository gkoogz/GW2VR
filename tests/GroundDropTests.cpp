#include <windows.h>
#include "PointerPresentation.h"
#include "PointerDepth.h"
#include <cstdio>
#include <stdexcept>
#include <vector>
using namespace vr;
static void expect(bool ok,const char* what) {if(!ok)throw std::runtime_error(what);}
struct Box {float x0,x1,y0,y1,z0,z1;};
// A small world: ground at y=0 and boxes, seen by a camera over it.
struct World {
    std::vector<Box> boxes;
    float slope{}; // of the ground along z
    float rough{}; // boards with gaps, metres up and down
    float hit(const float* o,const float* d) const {
        float best=1e9f;
        const float den=d[1]-slope*d[2];
        if(den<0) {
            float t=(slope*o[2]-o[1])/den;
            if(rough)t=(slope*o[2]-o[1]+rough*std::sin(23*(o[0]+t*d[0]))*std::cos(17*(o[2]+t*d[2])))/den;
            if(t>0)best=t;
        }
        for(const auto& b:boxes) {
            const float lo[]{b.x0,b.y0,b.z0},hi[]{b.x1,b.y1,b.z1};
            float a=0,e=1e9f;
            for(int k=0;k<3;++k) {
                if(std::abs(d[k])<1e-7f) {if(o[k]<lo[k]||o[k]>hi[k]){e=-1;break;}continue;}
                float p=(lo[k]-o[k])/d[k],q=(hi[k]-o[k])/d[k];if(p>q)std::swap(p,q);
                a=std::max(a,p);e=std::min(e,q);
            }
            if(a>0 && a<e)best=std::min(best,a);
        }
        return best;
    }
};
static good_render::Camera camera(float yaw,float pitch,float x,float y,float z) {
    good_render::Camera c{};
    const float cy=std::cos(yaw),sy=std::sin(yaw),cp=std::cos(pitch),sp=std::sin(pitch);
    c.position[0]=x;c.position[1]=y;c.position[2]=z;
    c.front[0]=sy*cp;c.front[1]=sp;c.front[2]=cy*cp;
    c.up[0]=-sy*sp;c.up[1]=cp;c.up[2]=-cy*sp;
    return c;
}
static void axes(const good_render::Camera& c,float (&r)[3]) {
    for(int k=0;k<3;++k) {const int a=(k+1)%3,b=(k+2)%3;r[k]=c.up[a]*c.front[b]-c.up[b]*c.front[a];}
}
constexpr int W=2560,H=1440;
constexpr float farAway=2000;
struct Shot {
    GroundDrop drop;PresentedPick pick;PointerRect box;float world[3];
};
static void toWorld(const PresentedPick& p,float (&out)[3]) {
    float r[3];const auto c=p.source.camera();axes(c,r);
    for(int k=0;k<3;++k)out[k]=c.position[k]+p.local[0]*r[k]+p.local[1]*c.up[k]+p.local[2]*c.front[k];
}
// Reads what the add-on reads: only its own rectangle of the depth image.
static Shot shoot(const World& w,const good_render::Camera& c,Lens lens,float px,float py,float pz) {
    float r[3];axes(c,r);
    float l[3]{};const float d[]{px-c.position[0],py-c.position[1],pz-c.position[2]};
    for(int k=0;k<3;++k) {l[0]+=d[k]*r[k];l[1]+=d[k]*c.up[k];l[2]+=d[k]*c.front[k];}
    const int x=int((.5f+.5f*l[0]/(l[2]*lens.tanX))*W),y=int((.5f-.5f*l[1]/(l[2]*lens.tanY))*H);
    expect(x>=0 && x<W && y>=0 && y<H,"Test point outside the picture");
    const float feet[]{0,0,0},arm[]{0,2,-4};
    const auto s=PointerSample::capture(c,lens,feet,.5f,.5f,(x+.5f)/W,(y+.5f)/H,1,arm);
    const auto box=s.area(W,H);
    expect(box.cols>0 && box.cols<=PointerRect::maxSide && box.rows<=PointerRect::maxRows && box.left>=0 && box.top>=0 &&
           box.left+box.cols<=W && box.top+box.rows<=H && x>=box.left && x<box.left+box.cols && y>=box.top && y<box.top+box.rows,"Unsafe rectangle");
    std::vector<float> pixels(size_t(box.cols)*box.rows);
    for(int j=0;j<box.rows;++j)for(int i=0;i<box.cols;++i) {
        const float a=(2*(i+box.left+.5f)/W-1)*lens.tanX,b=(1-2*(j+box.top+.5f)/H)*lens.tanY;
        float v[3];for(int k=0;k<3;++k)v[k]=a*r[k]+b*c.up[k]+c.front[k];
        pixels[size_t(j)*box.cols+i]=std::min(1.f,w.hit(c.position,v)/farAway);
    }
    const PointerPatch patch{box,pixels.data(),box.cols,farAway};
    const float inverse=patch.read(s.u,s.v);
    Shot out;
    out.box=box;
    out.drop=GroundDrop::find(patch,s.relative,feet,lens,s.u,s.v,inverse,7);
    out.pick.source=PointerCamera::capture(c);out.pick.time=1;out.pick.generation=7;
    std::copy_n(out.drop.local,3,out.pick.local);
    out.pick.lower(out.drop);
    toWorld(out.pick,out.world);
    return out;
}
int main() try {
    const Lens lens{.95f,.534f};
    unsigned bodies=0,flat=0;
    float worst=0;
    // Bodies of several sizes, off to the side too, from low and high cameras.
    for(float pitch:{-.15f,-.35f,-.6f,-.9f})for(float yaw:{-.35f,0.f,.4f})for(float away:{5.f,9.f,16.f,24.f})for(float tall:{1.1f,1.8f,3.f}) {
        const float high=1.6f+away*std::tan(-pitch)*.8f;
        const auto c=camera(yaw,pitch,0,high,0);
        const float bx=away*std::sin(.1f),bz=away;
        World w;
        w.boxes.push_back({bx-.35f,bx+.35f,0,tall,bz-.25f,bz+.25f});
        for(float part:{.35f,.6f,.85f}) {
            float r[3];axes(c,r);
            const float d[]{bx-c.position[0],tall*part-c.position[1],bz-.25f-c.position[2]};
            const float z=d[0]*c.front[0]+d[1]*c.front[1]+d[2]*c.front[2];
            const float x=(d[0]*r[0]+d[1]*r[1]+d[2]*r[2])/(z*lens.tanX),y=(d[0]*c.up[0]+d[1]*c.up[1]+d[2]*c.up[2])/(z*lens.tanY);
            const float fy=(-c.position[1]*c.up[1]+d[2]*c.up[2]+d[0]*c.up[0])/((d[0]*c.front[0]-c.position[1]*c.front[1]+d[2]*c.front[2])*lens.tanY);
            // Its feet and some ground before them have to be in the picture
            // and within reach.
            if(!(z>.5f && std::abs(x)<.9f && std::abs(y)<.9f && fy>-.8f && (y-fy)*.5f*H<H/3-90))continue;
            const auto s=shoot(w,c,lens,bx,tall*part,bz-.25f);
            const float off=std::hypot(s.world[0]-bx,s.world[2]-(bz-.25f));
            if(!s.drop)std::printf("pitch %.2f yaw %.2f away %.0f tall %.1f part %.2f: no ground\n",pitch,yaw,away,tall,part);
            expect(bool(s.drop),"A body kept the skill in the air");
            worst=std::max({worst,off,std::abs(s.world[1])});
            ++bodies;
        }
        // Open ground stays exactly where it was picked.
        World empty;
        const auto s=shoot(empty,camera(0,pitch,0,high,0),lens,0,0,high/std::tan(-pitch));
        expect(!s.drop,"Open ground was moved");++flat;
    }
    std::printf("%u picks on bodies, at most %.2f m from the ground under them. %u on open ground.\n",bodies,worst,flat);
    expect(bodies>60 && worst<.3f,"Not the ground under the body");
    const auto c=camera(0,-.35f,0,4,0);
    // The top of a crate is something to stand on.
    {World w;w.boxes.push_back({-.6f,.6f,0,1.1f,8,9.2f});
     expect(!shoot(w,c,lens,0,1.1f,8.6f).drop,"The top of a crate was left");
     const auto s=shoot(w,c,lens,0,.6f,8);expect(s.drop && std::abs(s.world[1])<.1f,"The side of a crate");}
    // Sloping ground, up and down.
    for(float slope:{-.25f,.2f}) {
        World w;w.slope=slope;
        const auto at=[&](float z){return slope*z;};
        expect(!shoot(w,c,lens,0,at(9),9).drop,"Sloping ground was moved");
        w.boxes.push_back({-.35f,.35f,at(9)-.3f,at(9)+1.8f,9,9.5f});
        const auto s=shoot(w,c,lens,0,at(9)+1.1f,9);
        expect(s.drop && std::abs(s.world[1]-at(9))<.35f,"A body on a slope");
    }
    // Boards with gaps, far away, from a low camera.
    for(float away:{8.f,14.f,22.f}) {
        World w;w.rough=.05f;w.boxes.push_back({-.3f,.3f,0,1.8f,away,away+.4f});
        const auto s=shoot(w,camera(0,-.2f,0,1.5f+.3f*away,0),lens,0,1.6f,away);
        std::printf("rough ground at %.0f m: %.2f\n",away,s.world[1]);
        expect(s.drop && std::abs(s.world[1])<.2f,"Rough ground");
    }
    // Something in the air, with the ground or another body far behind it.
    {World w;w.boxes.push_back({-.3f,.3f,1.9f,2.3f,8,8.3f});
     const auto s=shoot(w,c,lens,0,2.1f,8);expect(s.drop && std::abs(s.world[1])<.1f && std::abs(s.world[2]-8)<.2f,"Under a flying body");}
    // Another body in front hides the feet of the picked one.
    {World w;w.boxes.push_back({-.35f,.35f,0,1.8f,9,9.5f});w.boxes.push_back({-.35f,.35f,0,.9f,7.6f,8});
     const auto s=shoot(w,c,lens,0,1.5f,9);expect(!s.drop || std::abs(s.world[1])<.35f,"Feet behind another body");}
    // The reading belongs to an older camera and another spot of the body.
    {World w;w.boxes.push_back({-.35f,.35f,0,1.8f,9,9.5f});
     const auto s=shoot(w,c,lens,0,1.4f,9);
     const auto now=camera(.1f,-.3f,.2f,4.1f,.3f);
     float r[3];axes(now,r);
     const auto pick=[&](float x,float y,float z) {
        PresentedPick p;p.source=PointerCamera::capture(now);p.time=1;p.generation=7;
        const float d[]{x-now.position[0],y-now.position[1],z-now.position[2]};
        for(int k=0;k<3;++k) {p.local[0]+=d[k]*r[k];p.local[1]+=d[k]*now.up[k];p.local[2]+=d[k]*now.front[k];}
        return p;
     };
     auto p=pick(.2f,.8f,9);float at[3];
     expect(p.lower(s.drop),"The same body in a newer camera");toWorld(p,at);
     expect(std::abs(at[1])<.1f && std::abs(at[0]-.2f)<.01f && std::abs(at[2]-9)<.01f,"Lowered to the wrong place");
     p=pick(3,.8f,9);expect(!p.lower(s.drop),"A reading used elsewhere");
     p=pick(0,0,9);expect(!p.lower(s.drop),"The feet themselves were moved");
     p=pick(0,1,9);p.generation=8;expect(!p.lower(s.drop),"A reading from another world");}
    std::puts("The ground under a body is found.");
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"FAILED: %s\n",e.what());return 1;}
