#include "HudDraw.h"
#include "HudPrograms.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <utility>
#include <vector>

namespace vr {
bool HudDraw::init(ID3D11Device* d) {
    if(!d) return false;
    if(device_.Get()==d)return ready_;
    *this={};
    device_=d;
    D3D11_INPUT_ELEMENT_DESC attrs[]{
        {"TEXCOORD",0,DXGI_FORMAT_R32G32B32A32_FLOAT,0,0,D3D11_INPUT_PER_INSTANCE_DATA,1},
        {"TEXCOORD",1,DXGI_FORMAT_R32_FLOAT,0,16,D3D11_INPUT_PER_INSTANCE_DATA,1},
        {"TEXCOORD",2,DXGI_FORMAT_R32G32_FLOAT,0,20,D3D11_INPUT_PER_INSTANCE_DATA,1},
        {"TEXCOORD",3,DXGI_FORMAT_R32G32B32A32_FLOAT,0,28,D3D11_INPUT_PER_INSTANCE_DATA,1},
        {"TEXCOORD",4,DXGI_FORMAT_R32_FLOAT,0,44,D3D11_INPUT_PER_INSTANCE_DATA,1},
        {"TEXCOORD",5,DXGI_FORMAT_R32G32B32_FLOAT,0,48,D3D11_INPUT_PER_INSTANCE_DATA,1},
        {"TEXCOORD",6,DXGI_FORMAT_R32G32B32_FLOAT,0,60,D3D11_INPUT_PER_INSTANCE_DATA,1},
        {"TEXCOORD",7,DXGI_FORMAT_R32G32B32_FLOAT,0,72,D3D11_INPUT_PER_INSTANCE_DATA,1}};
    static_assert(sizeof(Rect)==84);
    D3D11_BLEND_DESC bd{};auto& b=bd.RenderTarget[0];
    b.BlendEnable=TRUE;b.SrcBlend=b.SrcBlendAlpha=D3D11_BLEND_ONE;
    b.DestBlend=b.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
    b.BlendOp=b.BlendOpAlpha=D3D11_BLEND_OP_ADD;b.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc=D3D11_COMPARISON_NEVER;sd.MaxAnisotropy=1;
    D3D11_BUFFER_DESC cb{};cb.ByteWidth=sizeof(Params);cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;
    ready_=SUCCEEDED(d->CreateVertexShader(hudProgram::vs,sizeof(hudProgram::vs),nullptr,&vs_)) &&
        SUCCEEDED(d->CreatePixelShader(hudProgram::ps,sizeof(hudProgram::ps),nullptr,&ps_)) &&
        SUCCEEDED(d->CreateInputLayout(attrs,UINT(std::size(attrs)),hudProgram::vs,sizeof(hudProgram::vs),&layout_)) &&
        SUCCEEDED(d->CreateBlendState(&bd,&blend_)) && SUCCEEDED(d->CreateSamplerState(&sd,&sampler_)) &&
        SUCCEEDED(d->CreateBuffer(&cb,nullptr,&params_)) && SUCCEEDED(d->CreateRasterizerState(&rd,&raster_));
    return ready_;
}

// One small height field per changed layout, never per eye. Leave the
// original desk intact if the optional texture cannot be allocated.
bool HudDraw::upload(ID3D11DeviceContext* c,const HudDetail& data) noexcept {
    if(!data.active())return false;
    D3D11_TEXTURE2D_DESC d{};
    if(detail_)detail_->GetDesc(&d);
    if(d.Width!=data.nx || d.Height!=data.ny || !detailView_){
        d.Width=data.nx;d.Height=data.ny;d.Format=DXGI_FORMAT_R8G8_UNORM;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Usage=D3D11_USAGE_DYNAMIC;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        ComPtr<ID3D11Texture2D> image;
        ComPtr<ID3D11ShaderResourceView> read;
        if(FAILED(device_->CreateTexture2D(&d,nullptr,&image)) ||
           FAILED(device_->CreateShaderResourceView(image.Get(),nullptr,&read)))return false;
        detail_=std::move(image);detailView_=std::move(read);
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if(FAILED(c->Map(detail_.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped)))return false;
    for(unsigned j=0;j<data.ny;++j)
        std::memcpy(static_cast<char*>(mapped.pData)+size_t(j)*mapped.RowPitch,
                    data.field.data()+size_t(j)*data.nx,size_t(data.nx)*sizeof(HudDetail::Pixel));
    c->Unmap(detail_.Get(),0);
    return true;
}

// Cut holes only where a real, positioned label will draw. A changed
// rectangle list costs one small vertex upload, no second HUD bitmap.
bool HudDraw::partition(ID3D11DeviceContext* ctx,const std::shared_ptr<const HudFrame>& frame,bool curved) {
    if(frame_==frame && curved_==curved)return true;
    const unsigned w=frame->width,h=frame->height;
    std::vector<Rect> quads;
    std::vector<float> layers; // stacking key of each label rectangle
    float panelArea=0;
    std::vector<unsigned> rows{0,h};
    std::vector<const WorldCaption*> labels;
    for(const auto& c:frame->labels) {
        if(!(c.metres>.1f && c.metres<10000 && c.left<c.right && c.top<c.bottom &&
            c.right<=w && c.bottom<=h)) continue;
        labels.push_back(&c);
    }
    // Too many at once lose the farthest, never the whole interface.
    if(labels.size()>mostLabels) {
        std::nth_element(labels.begin(),labels.begin()+mostLabels,labels.end(),[](auto a,auto b){
            const bool hit=a->kind==WorldCaption::Kind::Number,other=b->kind==WorldCaption::Kind::Number;
            return hit!=other ? hit:a->metres!=b->metres ? a->metres<b->metres:a<b;
        });
        labels.resize(mostLabels);
    }
    for(const auto* c:labels)if(!c->isolated){rows.push_back(c->top);rows.push_back(c->bottom);}
    std::sort(rows.begin(),rows.end());
    rows.erase(std::unique(rows.begin(),rows.end()),rows.end());
    std::sort(labels.begin(),labels.end(),[](auto a,auto b){return a->left<b->left;});
    // Desk rows all share the same horizontal mesh. Subdivide tall
    // bands before projection, retaining the original sampling bounds
    // so filtering across an internal grid line stays continuous.
    std::array<std::vector<Rect>,columns.size()> groups;
    const auto sheet=[&](const WorldCaption& a,float& x,float& y,float& opacity) {
        x=(float(a.ink.x)-a.left)/w;
        y=(float(a.ink.y)+frame->nameRows-a.top)/frame->rows();
        opacity=a.ink.opacity;
    };
    auto rect=[&](unsigned l,unsigned t,unsigned r,unsigned b,float depth,const WorldCaption* label=nullptr,
                  const WorldCaption* over=nullptr) {
        if(l>=r || t>=b)return;
        Rect strip{float(l)/w,float(t)/h,float(r)/w,float(b)/h,depth,float(t)/h,float(b)/h};
        if(depth>0){
            if(label && label->isolated)strip.ink=1;
            if(label && frame->individual(*label))sheet(*label,strip.sheetX,strip.sheetY,strip.opacity);
            if(over) {
                // Negative under the art instead of over it. Bars are thin
                // paint, there the letters are also taken out of the colour.
                sheet(*over,strip.overX,strip.overY,strip.overOpacity);
                if(over->order<label->order)
                    strip.overOpacity=-strip.overOpacity-(label->kind==WorldCaption::Kind::Fill?2.f:0.f);
            }
            if(label){strip.band=label->band;strip.height=label->sight.goal;strip.unseen=label->unseen;}
            if(label && label->kind==WorldCaption::Kind::Number)strip.ink=-1;
            if(label && label->contact.present()){
                const auto& p=label->contact;
                // Measure the artwork from its rasterized origin. The
                // shader adds the correction back for the world pivot,
                // so the true subpixel ray and source UVs stay unchanged.
                const bool native=size_t(label-frame->labels.data())<frame->nativeLabels;
                const float x=native?label->rasterX:0,y=native?label->rasterY:0;
                strip.contactX=(p.x+x)/w;strip.contactY=(p.y+y)/h;
                strip.dx=(p.dx-x)/w;strip.dy=(p.dy-y)/h;
            }
            quads.push_back(strip);
            layers.push_back(label && label->sight.layer>0 ? label->sight.layer:depth);
            return;
        }
        constexpr unsigned mesh=columns.back();
        const auto& blocks=depth==-2?frame->windows:frame->artwork;
        const unsigned n=((b-t)*HudProjection::rows+h-1)/h;
        unsigned top=t;
        for(unsigned i=1;i<=n;i++){
            const unsigned bottom=t+(b-t)*i/n;
            strip.v1=float(bottom)/h;
            const auto add=[&](unsigned first,unsigned last) {
                const unsigned start=std::max(first,mesh*l/w);
                const unsigned stop=std::min(last,(mesh*r+w-1)/w);
                if(start>=stop)return;
                auto piece=strip;
                piece.u0=std::max(piece.u0,float(start)/mesh);
                piece.u1=std::min(piece.u1,float(stop)/mesh);
                if(piece.u0>=piece.u1)return;
                auto& dst=depth==-2 ? groups.back() :
                    groups[std::lower_bound(columns.begin(),columns.end(),stop-start)-columns.begin()];
                dst.push_back(piece);
                panelArea+=(piece.u1-piece.u0)*(piece.v1-piece.v0);
            };
            if(!frame->sparse)add(0,mesh);
            else if(curved)blocks.runs<mesh>(w,top,bottom,add);
            else {
                // Flat strips have just two triangles. Keep their original
                // diagonal so raster precision cannot shift a fine stroke.
                bool populated=false;
                blocks.runs<mesh>(w,top,bottom,[&](unsigned first,unsigned last){
                    populated|=first*w<r*mesh && last*w>l*mesh;
                });
                if(populated)add(0,mesh);
            }
            strip.v0=strip.v1;
            top=bottom;
        }
    };
    for(size_t k=1;k<rows.size();k++){
        const unsigned t=rows[k-1],b=rows[k];
        unsigned cursor=0;
        for(const auto* c:labels) if(!c->isolated && t>=c->top && t<c->bottom){
            rect(cursor,t,c->left,b,0);
            cursor=std::max(cursor,c->right);
        }
        rect(cursor,t,w,b,0);
    }
    if(frame->lowerWindow && frame->extraRows && frame->extraRows<=h){
        const auto a=frame->windowArea();
        rect(a.l,a.t,a.r,a.b,-2);
    }
    std::array<unsigned,columns.size()> sizes{};
    unsigned panels=0;
    for(size_t i=0;i<groups.size();++i){
        sizes[i]=unsigned(groups[i].size());
        panels+=sizes[i];
    }
    quads.reserve(panels+labels.size());
    for(const auto& group:groups)quads.insert(quads.end(),group.begin(),group.end());
    // Nearby labels can overlap. Only the final composite exists, so
    // assigning those same source pixels to both ranges creates a
    // stereo double. In draw order, the later rectangle owns the overlap.
    // Among the bars and icons of the names the smaller one does, so that
    // a large marker cannot take half of a bar along to its own distance.
    std::sort(labels.begin(),labels.end());
    const auto owns=[&](size_t j,size_t i) {
        const auto &a=*labels[j],&b=*labels[i];
        if(a.isolated!=b.isolated || i==j)return false;
        // Texts with letters of their own can be taken off a bar, below.
        if(frame->individual(a))return !a.unseen && !a.sameSpot(b) &&
            (a.order==b.order || a.order==WorldCaption::unordered || b.order==WorldCaption::unordered);
        if(!a.isolated)return j>i;
        const bool word=a.kind==WorldCaption::Kind::Text,other=b.kind==WorldCaption::Kind::Text;
        if(word!=other)return word;
        const auto size=[](const WorldCaption& q){return (q.right-q.left)*(q.bottom-q.top);};
        const unsigned own=size(a),theirs=size(b);
        return own!=theirs ? own<theirs:j>i;
    };
    // Bars and icons share pixels with the letters of other names. Those of
    // one name can be taken off again. Of two names, neither.
    struct Piece {unsigned left,top,right,bottom;const WorldCaption* own{};const WorldCaption* other{};bool crowded{};};
    std::vector<Piece> pieces;
    const auto outside=[&](Piece a,unsigned l,unsigned t,unsigned r,unsigned b) {
        const auto add=[&](unsigned x0,unsigned y0,unsigned x1,unsigned y1) {
            auto p=a;
            p.left=x0;p.top=y0;p.right=x1;p.bottom=y1;
            pieces.push_back(p);
        };
        if(a.top<t)add(a.left,a.top,a.right,t);
        if(b<a.bottom)add(a.left,b,a.right,a.bottom);
        if(a.left<l)add(a.left,t,l,b);
        if(r<a.right)add(r,t,a.right,b);
    };
    for(size_t i=0;i<labels.size();++i){
        pieces.clear();
        const auto& run=*labels[i];
        if(frame->individual(run)){
            rect(run.left,run.top,run.right,run.bottom,run.metres,&run);
            continue;
        }
        pieces.push_back({run.left,run.top,run.right,run.bottom});
        for(size_t j=0;j<labels.size() && !pieces.empty();++j){
            const auto& cover=*labels[j];
            if(!owns(j,i))continue;
            for(size_t k=pieces.size();k;--k){
                const auto a=pieces[k-1];
                const unsigned l=std::max(a.left,cover.left),r=std::min(a.right,cover.right);
                const unsigned t=std::max(a.top,cover.top),b=std::min(a.bottom,cover.bottom);
                if(l>=r || t>=b)continue;
                pieces[k-1]=pieces.back();pieces.pop_back();
                outside(a,l,t,r,b);
            }
        }
        if(run.isolated && run.order!=WorldCaption::unordered)
            for(size_t j=0;j<labels.size() && !pieces.empty();++j){
                const auto& cover=*labels[j];
                if(!frame->individual(cover) || cover.unseen || cover.order==WorldCaption::unordered ||
                   cover.order==run.order)continue;
                for(size_t k=pieces.size();k;--k){
                    const auto a=pieces[k-1];
                    const unsigned l=std::max(a.left,cover.left),r=std::min(a.right,cover.right);
                    const unsigned t=std::max(a.top,cover.top),b=std::min(a.bottom,cover.bottom);
                    if(l>=r || t>=b)continue;
                    auto& p=pieces[k-1];
                    p.left=l;p.top=t;p.right=r;p.bottom=b;
                    if(cover.sameSpot(run))p.own=&cover;
                    else {p.crowded=p.other!=nullptr;p.other=&cover;}
                    outside(a,l,t,r,b);
                }
                pieces.erase(std::remove_if(pieces.begin(),pieces.end(),[](const Piece& p){return p.crowded;}),pieces.end());
            }
        // Its own name painted over a bar that lies over yet another name
        // leaves a mix of three. Those few rows are mostly behind letters.
        if(run.kind==WorldCaption::Kind::Fill)
            pieces.erase(std::remove_if(pieces.begin(),pieces.end(),[&](const Piece& p){
                return p.own && p.other && p.other->order<run.order;}),pieces.end());
        for(const auto& p:pieces)rect(p.left,p.top,p.right,p.bottom,run.metres,&run,p.other?p.other:p.own);
    }
    // Keep the original game stacking order. Floating hits are painted
    // over names, including when a more distant actor took the hit.
    std::vector<unsigned> order(layers.size());
    for(unsigned i=0;i<order.size();++i)order[i]=i;
    std::stable_sort(order.begin(),order.end(),[&](unsigned a,unsigned b){
        const bool aHit=quads[panels+a].ink<0,bHit=quads[panels+b].ink<0;
        if(aHit!=bHit)return bHit;
        return layers[a]>layers[b];
    });
    std::vector<Rect> stacked;
    stacked.reserve(order.size());
    for(const auto i:order)stacked.push_back(quads[panels+i]);
    std::copy(stacked.begin(),stacked.end(),quads.begin()+panels);
    if(quads.empty()) return false;
    if(capacity_<quads.size()) {
        unsigned capacity=std::max(256u,unsigned(quads.size()*3/2));
        D3D11_BUFFER_DESC buf{};
        buf.ByteWidth=capacity*sizeof(Rect);buf.Usage=D3D11_USAGE_DYNAMIC;
        buf.BindFlags=D3D11_BIND_VERTEX_BUFFER;buf.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        ComPtr<ID3D11Buffer> vb;
        if(FAILED(device_->CreateBuffer(&buf,nullptr,&vb)))return false;
        rectangles_=std::move(vb);capacity_=capacity;
    }
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if(FAILED(ctx->Map(rectangles_.Get(),0,D3D11_MAP_WRITE_DISCARD,0,&mapped)))return false;
    std::memcpy(mapped.pData,quads.data(),quads.size()*sizeof(Rect));
    ctx->Unmap(rectangles_.Get(),0);
    accented_=upload(ctx,frame->detail);
    panelArea_=panelArea;
    curved_=curved;
    frame_=frame;bands_=sizes;panels_=panels;words_=unsigned(quads.size())-panels;return true;
}

HudDraw::Pair HudDraw::prepare(ID3D11DeviceContext* c,const Sample& sample,const Settings& s,uint64_t now,
                               const Theater* theater) noexcept {
    const auto previous=std::exchange(lastFreshPair_,uint64_t{});
    const auto& hud=sample.hud;
    const bool enabled=theater?s.hud:s.gameHud;
    const bool labels=theater?s.depthLayout.worldLabels:s.worldLabels;
    const float size=theater?s.depthLayout.nameSize:s.nameSize;
    const bool source=theater ? !sample.info.cameraOnly && sample.info.panel==GamePanel::Ordinary &&
        theater->aperture.valid() && sample.color && sample.world && sample.depth && sample.info.lens.valid() &&
        (enabled || labels) : sample.info.cameraOnly;
    // Reusing an atlas baked with the opposite label policy would either
    // hide all lettering or paint it twice during the mode switch.
    if(!c || (!enabled && !labels) || !hud || !sample.hudColor || !source ||
       hud->flatText!=(theater && !labels) ||
       hud->extraRows>hud->height || hud->width!=sample.info.width ||
       hud->height!=sample.info.height || !(s.worldScale>0.f) ||
       (hud->nameRows && hud->nameRows!=hud->height) || (hud->namePass && !hud->nameRows) ||
       hud->letterWidth>hud->width || (hud->letterRows && hud->letterRows!=HudFrame::pageSide)) {
        without+=c && (enabled || labels) && source;
        return {};
    }
    const bool fresh=hud->current(now,sample.info.generation);
    // If both producers stop, the first stereo pair after a long stall
    // can beat the next HUD decode by one frame. Display a complete
    // packet once, at its own camera, without renewing its input lifetime.
    // A continuing game with missing UI, a map change, and a second miss
    // must all clear it. Never borrow a previous texture for a new layout.
    if(!fresh) {
        // Expiry is relative to the packet, not to the last time we
        // drew it. A 78 ms old packet can already expire during a
        // 109 ms stall. Require both sources to be late and consume
        // the one-pair allowance exactly as for a longer stall.
        if(!previous || now<=previous || now-previous>400 ||
           !frame_ || !sample.info.capturedMs || sample.info.capturedMs>now ||
           now-sample.info.capturedMs<180 || !hud->decodedMs || hud->decodedMs>sample.info.capturedMs ||
           !hud->current(hud->decodedMs,sample.info.generation) || now-hud->time>400 ||
           frame_->generation!=hud->generation || frame_->width!=hud->width || frame_->height!=hud->height ||
           hud->time<frame_->time || hud->sequence<frame_->sequence) {++without;return {};}
    }
    const float aspect=float(hud->width)/hud->height;
    const auto panel=theater?theater->panel:s.hudPlacement(aspect);
    ComPtr<ID3D11Device> d;c->GetDevice(&d);
    try {
        if((!fresh && d.Get()!=device_.Get()) || !init(d.Get()) ||
           !partition(c,hud,panel.mesh() || hud->profile().active())) {++without;return {};}
    } catch(...) {++without;return {};}
    if(fresh)lastFreshPair_=now;
    Pair result{&sample,panel,theater?theater->sceneScale:s.worldScale,enabled,labels,
                std::isfinite(size)?std::clamp(size,75.f,200.f)*.01f:1.f,!fresh};
    result.theater=theater;
    return result;
}

bool HudDraw::draw(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,
                   const Eye& desk,const Eye& world,const good_render::Camera& anchor,const Pair& pair,
                   float signedHalfIpd,const Scene* scene) const noexcept {
    if(!pair.image || !ready_ || !frame_ || pair.image->hud!=frame_ || !w || !h || !rt || !c)return false;
    Params p{};
    const float rows=float(frame_->rows());
    p.atlas[0]=frame_->height/rows;
    p.atlas[1]=frame_->extraRows/rows;
    p.atlas[2]=.5f/frame_->width;p.atlas[3]=.5f/rows;
    const bool valid=p.place(pair.panel,desk,pair.scale,pair.theater?pair.theater->center:nullptr);
    if(valid && frame_->raised())p.raise(frame_->profile(),pair.panel);
    const bool panel=pair.hud && panels_ && valid;
    const auto& map=frame_->compass;
    if(panel && map.l<map.r && map.t<map.b && map.r<=frame_->width && map.b<=frame_->height &&
       std::none_of(std::begin(p.relief.rise),std::end(p.relief.rise),[](float k){return k<0;})) {
        // The complete bilinear footprint must lie on the opaque map. A
        // raised primary page would require a different inverse projection.
        p.mapUV[0]=(map.l+.5f)/frame_->width;p.mapUV[1]=(map.t+.5f)/rows;
        p.mapUV[2]=(map.r-.5f)/frame_->width;p.mapUV[3]=(map.b-.5f)/rows;
    }
    if(panel && (accented_ || p.mapUV[2]>0)){
        // At the desk origin all depths project to the same pixel. Avoid a
        // redundant perspective divide that can change a texture sample at
        // a texel boundary even with exactly zero parallax.
        if(accented_ && (p.seatOrigin[0]!=0 || p.seatOrigin[1]!=0 || p.seatOrigin[3]!=0))
            p.mapOrigin[3]=255.f*HudDetail::unit*HudDetail::gain(pair.panel);
        p.mapOrigin[0]=.5f*w*(p.seatOrigin[3]+p.seatOrigin[0]);
        p.mapOrigin[1]=.5f*h*(p.seatOrigin[3]-p.seatOrigin[1]);
        p.mapOrigin[2]=p.seatOrigin[3];
    }
    // Name measurements arrive asynchronously. Transform each contact
    // from its measured camera to this desktop image first. Only then
    // apply the physical eye baseline, exactly once, on the theater mesh.
    Eye reference{};
    if(pair.theater){
        if(!valid)return false;
        const auto lens=pair.image->info.lens;
        reference.left=-lens.tanX;reference.right=lens.tanX;
        reference.down=-lens.tanY;reference.up=lens.tanY;
    }
    CameraDelta delta{};
    bool labels=pair.names && words_ && relativeCamera(frame_->camera,anchor,delta) &&
        std::hypot(delta.translation[0],delta.translation[1],delta.translation[2])<80 &&
        eyePointMatrix({frame_->lens,1,0,.08f},pair.theater?reference:world,p.world,&delta);
    if(labels){
        p.grid[2]=frame_->lens.tanX;p.grid[3]=frame_->lens.tanY;
        p.name[0]=pair.nameScale;
    }
    if(labels && !pair.theater){
        // Put the shared eye midpoint and world up in the original
        // label camera's axes. Orientation changes must not rotate a
        // label about its contact or change its size on a fixed ray.
        const auto& q=world.orientation;
        const float right[]={1-2*(q[1]*q[1]+q[2]*q[2]),2*(q[0]*q[1]+q[2]*q[3]),
                             2*(q[0]*q[2]-q[1]*q[3])};
        for(int i=0;i<3;++i)for(int j=0;j<3;++j){
            const float v=(world.position[j]-right[j]*signedHalfIpd)*(j==2?-1.f:1.f);
            p.observer[i]+=delta.rotation[3*i+j]*(v-delta.translation[j]);
        }
        const auto& c0=frame_->camera;
        p.name[1]=c0.up[2]*c0.front[0]-c0.up[0]*c0.front[2];
        p.name[2]=c0.up[1];p.name[3]=c0.front[1];
        const unsigned mode=pair.nameMask;
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        if(scene && scene->depth && mode)scene->depth->GetDesc(&view);
        if(view.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D &&
           eyePointMatrix({frame_->lens,1,0,.08f},scene->eye,p.cover,&delta)) {
            ComPtr<ID3D11Resource> resource;
            ComPtr<ID3D11Texture2D> image;
            scene->depth->GetResource(&resource);
            if(SUCCEEDED(resource.As(&image))) {
                D3D11_TEXTURE2D_DESC size{};
                image->GetDesc(&size);
                for(int i=0;i<3;++i)for(int j=0;j<3;++j)
                    p.coverEye[i]+=delta.rotation[3*i+j]*(scene->eye.position[j]*(j==2?-1.f:1.f)-delta.translation[j]);
                p.coverEye[3]=float(std::min(mode,unsigned(lab::eyeVisibleWords)));
                p.coverSize[0]=float(size.Width);p.coverSize[1]=float(size.Height);
                p.coverSize[2]=scene->complete;
            }
        }
    }
    if(!panel && !labels)return false;
    D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
    c->RSSetViewports(1,&vp);c->RSSetState(raster_.Get());
    c->OMSetRenderTargets(1,&rt,nullptr);
    c->OMSetBlendState(blend_.Get(),nullptr,~0u);c->OMSetDepthStencilState(nullptr,0);
    c->UpdateSubresource(params_.Get(),0,nullptr,&p,0,0);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
    c->IASetInputLayout(layout_.Get());
    const UINT stride=sizeof(Rect),offset=0;
    c->IASetVertexBuffers(0,1,rectangles_.GetAddressOf(),&stride,&offset);
    c->GSSetShader(nullptr,nullptr,0);
    c->VSSetShader(vs_.Get(),nullptr,0);c->VSSetConstantBuffers(0,1,params_.GetAddressOf());
    c->PSSetShader(ps_.Get(),nullptr,0);c->PSSetConstantBuffers(0,1,params_.GetAddressOf());
    ID3D11ShaderResourceView* inputs[]{pair.image->hudColor.Get(),p.coverEye[3]?scene->depth:nullptr,
                                     accented_?detailView_.Get():nullptr};
    c->VSSetShaderResources(0,1,inputs);
    c->PSSetShaderResources(0,3,inputs);
    c->PSSetSamplers(0,1,sampler_.GetAddressOf());
    if(labels)c->DrawInstanced(4,words_,0,panels_);
    if(panel){
        if(!curved_)c->DrawInstanced(4,panels_,0,0);
        else {
            UINT start=0;
            for(size_t i=0;i<columns.size();++i)if(bands_[i]){
                c->DrawInstanced(2*(columns[i]+1),bands_[i],0,start);
                start+=bands_[i];
            }
        }
    }
    ID3D11ShaderResourceView* empty[3]{};
    c->VSSetShaderResources(0,1,empty);
    c->PSSetShaderResources(0,3,empty);
    ID3D11Buffer* none=nullptr;
    c->IASetVertexBuffers(0,1,&none,&stride,&offset);c->IASetInputLayout(nullptr);
    c->OMSetRenderTargets(0,nullptr,nullptr);c->OMSetBlendState(nullptr,nullptr,~0u);c->RSSetState(nullptr);
    return true;
}
} // namespace vr
