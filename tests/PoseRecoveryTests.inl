// The mesh check alone ends before the world colour and depth repair.
// Put the original body in both desktop inputs. Only the two moving
// meshes have an updated pose. A genuinely missing surface in the gap
// must still arrive in both eyes through each recovery path.
void poseRecovery(Replay& xr,const good_render::Camera& camera,float travel) {
    LitStereo lit;
    auto* gpu=xr.gpu.Get();
    auto* ctx=xr.ctx.Get();
    lit.init(gpu);
    D3D11_TEXTURE2D_DESC d{};
    d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    d.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> output,stage;
    ComPtr<ID3D11RenderTargetView> target;
    expect(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&output)) &&
           SUCCEEDED(gpu->CreateRenderTargetView(output.Get(),nullptr,&target)),"Lit actor target");
    d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    expect(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&stage)),"Lit actor inspection");
    const auto input=[&](DXGI_FORMAT format,const void* data) {
        auto td=d;td.Format=format;td.Usage=D3D11_USAGE_IMMUTABLE;
        td.BindFlags=D3D11_BIND_SHADER_RESOURCE;td.CPUAccessFlags=0;
        D3D11_SUBRESOURCE_DATA src{data,4*w,0};
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> result;
        expect(SUCCEEDED(gpu->CreateTexture2D(&td,&src,&texture)) &&
               SUCCEEDED(gpu->CreateShaderResourceView(texture.Get(),nullptr,&result)),"Lit actor input");
        return result;
    };
    Sample frame;
    frame.info.width=w;frame.info.height=h;frame.info.lens=lens;
    frame.info.zFar=f;frame.info.sequence=9;frame.info.capturedMs=1000;
    frame.info.camera=camera;frame.separated=true;
    std::vector<float> metres(w*h,1.f);
    std::vector<uint32_t> colors(w*h,0xffff0000u);
    // The attachment and torso are in separate regions of this fixture.
    for(UINT y=110;y<190;++y) for(UINT x=0;x<w;++x) {
        const bool moved=(x>=110 && x<190) || (x>=280 && x<360);
        const bool absent=x>=235 && x<260;
        if(!moved && !absent) continue;
        metres[y*w+x]=2.f/f;
        colors[y*w+x]=moved?0xff0000ffu:0xff00ffffu;
        // A stripe traverses both the overlap with the old torso and
        // the leading edge over the background. A depth-only colour
        // transfer leaves the stripe behind even with perfect poses.
        if((x>=143 && x<177) || (x>=313 && x<347)) colors[y*w+x]=0xff00ff00u;
        // A narrow foreground attachment covers part of the garment in
        // the desktop view. It uncovers the fabric when the pose changes.
        // The green stripe must be continuous at its new position, even
        // where its exact source texel belongs to something closer.
        if(x>=155 && x<160 && y>=133 && y<157) {
            metres[y*w+x]=1.5f/f;
            colors[y*w+x]=0xff00ffffu;
        }
    }
    frame.depth=input(DXGI_FORMAT_R32_FLOAT,metres.data());
    frame.world=input(DXGI_FORMAT_R8G8B8A8_UNORM,colors.data());
    expect(lit.measureReference(ctx,target.Get(),w,h,frame,[&](auto* rt,const Eye& original) {
        return xr.native.drawReference(ctx,rt,w,h,original,nullptr);
    }),"Actor desktop light reference");
    expect(travel>.22f && travel<.25f,"Actor recovery fixture did not expose the old position");
    unsigned errors=0,controls=0;
    for(unsigned path=0;path<3;++path) for(int side:{-1,1}) for(int transfer:{0,1}) {
        Eye eye;
        eye.position[0]=side*.032f;eye.down=-lens.tanY;eye.up=lens.tanY;
        xr.native.drawEye(ctx,target.Get(),w,h,eye,false,false,nullptr);
        expect(xr.native.submission().refreshed==2,"No pose before colour recovery");
        auto coverage=xr.native.poseCoverage();
        if(!transfer) coverage.streams=nullptr;
        const bool filled=lit.draw(ctx,target.Get(),w,h,eye,frame,xr.native.depthView(),
            true,false,false,false,true,path==2?nullptr:xr.native.walkingDepth(),path==0,side>0,
            LitStereo::Layer::Combined,coverage);
        expect(filled && lit.denseActive()==(path==0),"Actor recovery pass unavailable");
        ctx->CopyResource(stage.Get(),output.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        expect(SUCCEEDED(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&map)),"Actor recovery readback");
        unsigned body=0,hair=0,extra=0,wrong=0;
        for(int y=117;y<183;++y) {
            const auto* row=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(map.pData)+y*map.RowPitch);
            for(int x=0;x<20;++x) {
                const auto stale=[](Pixel p) {return p.b<40 &&
                    ((p.r>200 && p.g<40) || (p.g>200 && p.r<40));};
                body+=stale(row[115+x-side*4]);hair+=stale(row[285+x-side*4]);
            }
            for(int x=239;x<256;++x) {
                auto value=row[x-side*4];
                extra+=value.r>200 && value.g>200 && value.b<40;
            }
            for(int start:{0,170}) for(int x=149;x<204;++x) {
                if(x>=170 && x<176) continue;
                const auto p=row[x+start-side*4];
                const bool green=p.g>200 && p.r<40 && p.b<40;
                wrong+=green!=(x>=173);
            }
        }
        ctx->Unmap(stage.Get(),0);
        std::printf("Recovery path %u eye %d. Old torso %u, attachment %u, missing surface %u/1122.\n",
                    path,side,body,hair,extra);
        std::printf("Animated stripe mismatches %u, joined draws %u, light pass %d.\n",
                    wrong,xr.native.poseCoverage().streams->pairs(),int(lit.poseLighting()));
        if(!transfer) {
            expect(!lit.poseLighting() && wrong>200,"The motion control no longer exposes the split stripe");
            controls+=wrong;
        } else errors+=body+hair+(extra!=1122)+wrong+!lit.poseLighting();
    }
    std::printf("Two eyes, three paths. Stripe errors without transport %u, errors with transport %u.\n",controls,errors);
    expect(!errors,"Desktop lighting separated from the moving pose or dropped an unrelated object");
    // Recycled texture storage on the next map is insufficient to use
    // the previous labels, even when the lens and the frame number agree.
    const auto poses=xr.native.poseCoverage();
    expect(lit.poseRepair() && poses.moved.any(),"Missing repair witness");
    // Once the next full scene catches up there is no pose correction.
    // Its tag views are still valid. Binding them must be indistinguishable
    // from passing no tags, including pixels that were previously repaired.
    for(int side:{-1,1}) for(unsigned path=0;path<3;++path) {
        Eye still;
        still.position[0]=side*.032f;still.down=-lens.tanY;still.up=lens.tanY;
        std::vector<uint32_t> baseline(size_t(w)*h);
        for(unsigned trial=0;trial<2;++trial) {
            xr.native.draw(ctx,target.Get(),w,h,still);
            auto coverage=trial?xr.native.poseCoverage():PoseCoverage{};
            expect(!coverage.moved.any() && (!trial || (coverage.depth && coverage.labels)),
                   "Expected an unchanged actor with a measured reference");
            expect(lit.draw(ctx,target.Get(),w,h,still,frame,xr.native.depthView(),
                true,false,false,false,true,path==2?nullptr:xr.native.walkingDepth(),path==0,side>0,
                LitStereo::Layer::Combined,coverage) && !lit.poseRepair() && !lit.poseLighting(),
                "Unchanged pose ran motion repair");
            ComPtr<ID3D11ShaderResourceView> bound;
            for(UINT slot:{28u,29u}) {
                ctx->PSGetShaderResources(slot,1,bound.GetAddressOf());
                expect(!bound,"Pose pixel input leaked");
                ctx->CSGetShaderResources(slot,1,bound.GetAddressOf());
                expect(!bound,"Pose compute input leaked");
            }
            ctx->CopyResource(stage.Get(),output.Get());
            D3D11_MAPPED_SUBRESOURCE read{};
            expect(SUCCEEDED(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&read)),"Unchanged pose readback");
            bool same=true;
            for(UINT y=0;y<h;++y) {
                auto* row=static_cast<const uint8_t*>(read.pData)+size_t(y)*read.RowPitch;
                auto* saved=baseline.data()+size_t(y)*w;
                if(!trial) std::memcpy(saved,row,w*4);
                else if(std::memcmp(saved,row,w*4))same=false;
            }
            ctx->Unmap(stage.Get(),0);
            expect(same,"Inactive pose inputs changed eye pixels");
        }
    }
    std::printf("Unchanged pose. Both eyes and three paths matched all %u pixels.\n",w*h*6);
    ++frame.info.generation;
    Eye next;
    next.down=-lens.tanY;next.up=lens.tanY;
    xr.native.drawEye(ctx,target.Get(),w,h,next,false,false,nullptr);
    expect(lit.draw(ctx,target.Get(),w,h,next,frame,xr.native.depthView(),true,false,false,false,true,
                    xr.native.walkingDepth(),true,0,LitStereo::Layer::Combined,poses) &&
                    !lit.poseRepair() && !lit.poseLighting(),
           "Stale actor labels survived a map change");
}

// A desktop-only yellow occluder crosses the red body in the reference.
// The blue wall behind them is real eye geometry. Test the exact same
// poses with repair allowed to restore everything and with draw ownership.
void poseScreen(Replay& xr,const good_render::Camera& camera,bool fullSize,
                const std::vector<Snapshot>& actors,AnimationFeed& feed,const WalkAvatar& feet,UINT requested,bool circle) {
    auto* gpu=xr.gpu.Get();
    auto* ctx=xr.ctx.Get();
    const UINT width=fullSize?2560:640,height=fullSize?1440:360;
    const UINT edge=requested?requested:fullSize?1973:493;
    const bool supersample=edge>3036;
    Sample frame;
    frame.info.width=width;frame.info.height=height;frame.info.lens={1.2451705f,.7004084f};
    frame.info.zFar=100;frame.info.sequence=feed.scene;frame.info.capturedMs=1000;
    frame.info.camera=camera;frame.separated=true;
    auto& grid=frame.info.lens;
    auto input=[&](DXGI_FORMAT format,const void* data) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width;d.Height=height;d.ArraySize=d.SampleDesc.Count=d.MipLevels=1;
        d.Format=format;d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{data,4*width,0};
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11ShaderResourceView> view;
        expect(SUCCEEDED(gpu->CreateTexture2D(&d,&init,&texture)) &&
               SUCCEEDED(gpu->CreateShaderResourceView(texture.Get(),nullptr,&view)),"Desktop input");
        return view;
    };
    std::vector<float> depth(width*height,.04f);
    std::vector<uint32_t> color(width*height,0xffff0000u);
    for(unsigned j=0;j<height;++j) for(unsigned i=0;i<width;++i) {
        const float x=2*grid.tanX*((2*i+1.f)/width-1);
        const float y=2*grid.tanY*(1-(2*j+1.f)/height);
        const bool front=std::abs(x+1.f)<.06f && std::abs(y)<.095f;
        const bool body=(std::abs(x+.8f)<.32f || std::abs(x-.56f)<.32f) && std::abs(y)<.32f;
        if(front || body) {
            depth[j*width+i]=front?.014f:.02f;
            color[j*width+i]=front?0xff00ffffu:0xff0000ffu;
        }
    }
    frame.world=input(DXGI_FORMAT_R8G8B8A8_UNORM,color.data());
    frame.depth=input(DXGI_FORMAT_R32_FLOAT,depth.data());
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=edge;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;d.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target,staging;
    ComPtr<ID3D11RenderTargetView> output;
    expect(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&target)) &&
           SUCCEEDED(gpu->CreateRenderTargetView(target.Get(),nullptr,&output)),"Headset target");
    d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    expect(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&staging)),"Headset readback");
    LitStereo lit;
    lit.init(gpu);
    expect(lit.measureReference(ctx,output.Get(),edge,edge,frame,[&](auto* rt,const Eye& eye) {
        return xr.native.drawReference(ctx,rt,edge,edge,eye,nullptr);
    }),"Wide reference");
    if(supersample && !circle) {
        // Exercise both limits previously applied to the eye by mistake.
        // Reuse a synthetic mirror, without loading a game or an XR runtime.
        auto info=frame.info;
        info.camera.position[1]=2;
        const auto mirror=input(DXGI_FORMAT_B8G8R8A8_UNORM,color.data());
        expect(lit.prepareCoverage(edge,edge),"Large eye lost its scatter buffer");
        expect(lit.measureReflection(ctx,edge,edge,info,mirror.Get(),[&](const ReflectionPlane& plane) {
            return xr.native.reflectedDepth(ctx,edge,edge,plane);
        }),"Large eye lost its reflection depth");
        Eye reflected;
        reflected.left=-1.704754f;reflected.right=1.186753f;
        reflected.down=-1.742304f;reflected.up=1.163512f;
        expect(lit.reflection(ctx,edge,edge,reflected,info,mirror.Get())!=nullptr,"Large eye lost its reflection");
    }
    // Read the actual winning depths before and after repair. Counting
    // changes inside a projected box includes stray silhouette pixels.
    d.Format=DXGI_FORMAT_R32_TYPELESS;
    ComPtr<ID3D11Texture2D> zStaging;
    expect(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&zStaging)),"Eye depth readback");
    const auto inspectDepth=[&](std::vector<float>& values) {
        ComPtr<ID3D11Resource> surface;
        xr.native.depthView()->GetResource(&surface);
        ctx->CopyResource(zStaging.Get(),surface.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        expect(SUCCEEDED(ctx->Map(zStaging.Get(),0,D3D11_MAP_READ,0,&mapped)),"Map eye depths");
        for(unsigned y=0;y<edge;++y)
            std::memcpy(values.data()+size_t(y)*edge,static_cast<const BYTE*>(mapped.pData)+size_t(y)*mapped.RowPitch,edge*4);
        ctx->Unmap(zStaging.Get(),0);
    };
    std::vector<float> before(edge*edge),after(edge*edge);
    struct Step { const char* name;float x,z,steer,head; };
    const Step inputs[]={{"W",0,.24f,0,0},{"S",0,-.24f,0,0},{"A",-.24f,0,0,0},{"D",.24f,0,0,0},
        {"W+turn",.04f,.23f,.14f,-.08f},{"S+turn",.04f,-.23f,-.14f,.08f},
        {"A+turn",-.23f,.04f,.18f,.12f},{"D+turn",.23f,.04f,-.18f,-.12f}};
    unsigned step=0,failed=0;
    for(const auto& sample:inputs) {
        if(supersample && &sample!=&inputs[0] && &sample!=&inputs[7]) continue;
        using namespace DirectX;
        // Sample eight directions around a target. Steering moves the
        // horizontal seat. The source camera follows a different pitch
        // and the eye rays follow the full roll, yaw and pitch of the head.
        const float phase=XM_2PI*float(&sample-inputs)/8.f;
        auto run=sample;
        if(circle) {
            run.head=.16f*std::sin(phase);
            if(!run.steer) run.steer=run.z+run.x>0?.13f:-.13f;
        }
        const float pitch=circle?.18f*std::cos(phase):0;
        const float roll=circle?.06f*std::sin(phase+.34f):0;
        const float tilt=circle?.24f*std::cos(phase-.26f):0;
        auto packet=std::make_shared<AnimationFrame>();
        packet->ordinal=2+step;packet->time=1040+9*step;
        ++step;
        packet->player=feet;packet->player.position[0]+=run.x;packet->player.position[2]+=run.z;
        auto& cam=packet->camera;
        const float dx=std::sin(run.steer),dz=std::cos(run.steer);
        cam=camera;
        cam.front[0]=dx*std::cos(tilt);cam.front[1]=std::sin(tilt);cam.front[2]=dz*std::cos(tilt);
        cam.up[0]=-dx*std::sin(tilt);cam.up[1]=std::cos(tilt);cam.up[2]=-dz*std::sin(tilt);
        cam.position[0]=run.x-2*cam.front[0];cam.position[1]=-2*cam.front[1];cam.position[2]=2+run.z-2*cam.front[2];
        const auto projection=XMMatrixTranslation(-cam.position[0],-cam.position[1],-cam.position[2])*
            XMMatrixRotationY(-run.steer)*XMMatrixRotationX(tilt)*XMMatrixPerspectiveFovLH(cam.fov,cam.aspect,n,f);
        auto body=actors[0].cb,vb=actors[1].vb;
        XMFLOAT4X4 world;
        XMStoreFloat4x4(&world,XMMatrixTranslation(run.x-.8f,0,run.z)*projection);
        std::memcpy(body.data(),&world,sizeof world);
        for(unsigned i=0;i<4;++i) {
            auto* p=vb.data()+actors[1].stride*i;
            float pos[3];std::memcpy(pos,p,sizeof pos);pos[0]+=run.x;pos[2]+=run.z;
            std::memcpy(p,pos,sizeof pos);
        }
        XMStoreFloat4x4(&world,projection);
        expect(packet->place(2,body.data(),UINT(body.size())) &&
               packet->place(3,&world,sizeof world,vb.data(),UINT(vb.size())),"Walking packet");
        feed.publish(packet);
        xr.native.animate(ctx,camera,feet,1000,packet->time+1);
        for(int side:{-1,1}) {
            Eye eye;
            eye.left=side<0?-1.704754f:-1.215805f;eye.right=side<0?1.186753f:1.667855f;
            eye.down=side<0?-1.742304f:-1.724026f;eye.up=side<0?1.163512f:1.175661f;
            const float yaw=run.head-run.steer;
            const auto q=XMQuaternionRotationRollPitchYaw(pitch,yaw,roll);
            XMFLOAT4 orientation;
            XMStoreFloat4(&orientation,q);
            std::memcpy(eye.orientation,&orientation,sizeof(orientation));
            XMFLOAT3 ipd;
            XMStoreFloat3(&ipd,XMVector3Rotate(XMVectorSet(side*.032f,0,0,0),q));
            eye.position[0]=ipd.x+run.x-1.6f*dx;
            eye.position[1]=ipd.y+.09f;eye.position[2]=ipd.z-2-run.z+1.6f*dz;
            XMFLOAT4X4 rays;
            XMStoreFloat4x4(&rays,XMMatrixRotationQuaternion(q));
            unsigned ghost[2]{},foreground[2]{},current[2]{},lost[2]{};
            for(int trial=0;trial<2;++trial) {
                xr.native.drawEye(ctx,output.Get(),edge,edge,eye,false,true,nullptr);
                const auto poses=xr.native.poseCoverage();
                expect(poses.depth && poses.moved.any() && xr.native.submission().poseTime==packet->time,
                       "No fresh actor labels at headset scale");
                inspectDepth(before);
                expect(lit.draw(ctx,output.Get(),edge,edge,eye,frame,xr.native.depthView(),
                    true,false,true,false,true,xr.native.walkingDepth(),true,side>0,
                    LitStereo::Layer::Combined,trial?poses:PoseCoverage{}),"Wide pose recovery");
                ctx->CopyResource(staging.Get(),target.Get());
                inspectDepth(after);
                D3D11_MAPPED_SUBRESOURCE map{};
                expect(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map)),"Wide eye inspection");
                for(UINT j=0;j<edge;++j) {
                    const auto* row=reinterpret_cast<const Pixel*>(static_cast<const BYTE*>(map.pData)+j*map.RowPitch);
                    for(UINT i=0;i<edge;++i) {
                        const auto p=row[i];
                        const auto k=j*edge+i;
                        if(p.r>200 && p.g>200 && p.b<40) {++foreground[trial];continue;}
                        const float u=eye.left+(i+.5f)*(eye.right-eye.left)/edge;
                        const float v=eye.up-(j+.5f)*(eye.up-eye.down)/edge;
                        const float slope=rays._33-u*rays._13-v*rays._23;
                        const bool mesh=before[k]>0 && .08f*slope<(2.75f+eye.position[2])*before[k];
                        if(mesh) {++current[trial];lost[trial]+=after[k]!=before[k];}
                        if(after[k]!=before[k] || (!mesh && p.r>200 && p.g<40 && p.b<40)) ++ghost[trial];
                    }
                }
                ctx->Unmap(staging.Get(),0);
            }
            std::printf("%s%s %ux%u to %u eye %d. Old %u -> %u, occluder %u -> %u, current %u -> %u, replaced %u -> %u.\n",
                circle?"Ring ":"",run.name,width,height,edge,side,ghost[0],ghost[1],foreground[0],foreground[1],
                current[0],current[1],lost[0],lost[1]);
            const bool control=switches::cleanEdges.on() ? !ghost[0] && !lost[0] : ghost[0]>200;
            failed+=!(control && !ghost[1] && !lost[1] && foreground[0]>50 &&
                      foreground[0]==foreground[1] && current[0]>500 && current[0]==current[1]);
        }
    }
    expect(!failed,"Mixed resolution resurrected a pose or removed a foreground surface");
}
