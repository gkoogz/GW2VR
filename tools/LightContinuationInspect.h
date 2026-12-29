#pragma once
#ifndef GW2VR_TEST_SPARSE_LIGHT
#error "Only include in the standalone lighting continuation trial"
#endif

// Included inside light_continuation. Capture an actual failing pixel on
// the unchanged shaders first, then compare the instrumented replay to
// *both* its original float and stored-code answers. A probe whose own
// compiler changes the result cannot identify the numerical origin.
constexpr const char* fields[]{"uv_z_center","dz_slope","hit_incidence","normal_detail",
    "plain_sourceZ","relight_supported","pre_join_coarse","seen_total","material_strength",
    "join_ratio","post_join","history_share","output"};
constexpr UINT fieldCount=UINT(sizeof(fields)/sizeof(*fields));
inline ComPtr<ID3D11PixelShader> instrument(ID3D11Device* device,bool opaque,bool saved) {
    static ComPtr<ID3DBlob> programs[2][2];
    auto& code=programs[opaque][saved];
    if(!code) {
        std::string s=saved?broad(false,false):std::string(LitStereo::sparseShaderSource());
        s.insert(locate(s,"float3 joinMeasured("),R"hlsl(
Texture2D<uint> focusPixel:register(t123);
RWTexture2D<float4> focusOutput:register(u4);
static float4 focus0=0,focus1=0,focus2=0,focus3=0,focus4=0,focus5=0,focus6=0;
static float4 focus7=0,focus8=0,focus9=0,focus10=0,focus11=0;
)hlsl");
        replaceOnce(s,"if(total<=0) return estimate;",R"hlsl(
    focus7=float4(seen,total);
    focus8=float4(material,strength);
    if(total<=0) return estimate;
)hlsl");
        replaceOnce(s,"return estimate*lerp(1,ratio,strength*total/(total+.1));",R"hlsl(
    focus9=float4(ratio,strength*total/(total+.1));
    return estimate*lerp(1,ratio,strength*total/(total+.1));
)hlsl");
        replaceOnce(s,"extension=relight(r,plain,matched,supported);",R"hlsl(
            focus0=float4(uv,z,centerZ);
            focus1=float4(dz,r.slope);
            focus2=float4(r.hit,r.incidence);
            focus3=float4(r.normal,r.detail);
            focus4=float4(plain,sourceZ);
            extension=relight(r,plain,matched,supported);
            focus5=float4(extension,supported);
)hlsl");
        replaceOnce(s,"coarse=max(missing,coarse*supported);",
                    "coarse=max(missing,coarse*supported);focus6=float4(extension,coarse);");
        const auto after=locate(s,";",locate(s,"extension=saturate(joinMeasured("))+1;
        s.insert(after,"\n        focus10=float4(extension,1);\n");
        replaceOnce(s,"known.rgb=lerp(extension,known.rgb,share);",
                    "focus11=float4(known.rgb,share);known.rgb=lerp(extension,known.rgb,share);");
        s.insert(locate(s,"return o;",locate(s,"LightWhole ps(float4 p:SV_Position)")),R"hlsl(
    if(uint(p.y)*uint(targetSize.x)+uint(p.x)==focusPixel.Load(int3(0,0,0))) {
        focusOutput[uint2(0,0)]=focus0;  focusOutput[uint2(1,0)]=focus1;
        focusOutput[uint2(2,0)]=focus2;  focusOutput[uint2(3,0)]=focus3;
        focusOutput[uint2(4,0)]=focus4;  focusOutput[uint2(5,0)]=focus5;
        focusOutput[uint2(6,0)]=focus6;  focusOutput[uint2(7,0)]=focus7;
        focusOutput[uint2(8,0)]=focus8;  focusOutput[uint2(9,0)]=focus9;
        focusOutput[uint2(10,0)]=focus10;focusOutput[uint2(11,0)]=focus11;
        focusOutput[uint2(12,0)]=o.colour;
    }
)hlsl");
        const D3D_SHADER_MACRO macros[]={{"BEFORE_REFRACTION","1"},{nullptr,nullptr}};
        ComPtr<ID3DBlob> errors;
        if(FAILED(vr::cache::exact(s.data(),s.size(),"ContinuationTrace",opaque?macros:nullptr,nullptr,"ps","ps_5_0",
                    D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors)))
            throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"Trace PS");
    }
    ComPtr<ID3D11PixelShader> ps;
    check(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps),"Trace PS");
    return ps;
}
inline float value(uint32_t word) {
    float f{};
    std::memcpy(&f,&word,sizeof f);
    return f;
}
template<class Harness,class Draw>
void inspectDifference(Harness& cost,UINT id,UINT w,UINT h,UINT at,uint32_t original,uint32_t candidate,
                       Probe& probe,sparse_light::recover::Upload& source,Target& target,Draw& draw) {
    constexpr auto fmt=DXGI_FORMAT_R32G32B32A32_FLOAT;
    auto* ctx=cost.ctx.Get();
    auto large=cost.texture(w,h,fmt,D3D11_BIND_RENDER_TARGET);
    auto point=cost.texture(1,1,fmt,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> precise;
    check(cost.device->CreateRenderTargetView(large.Get(),nullptr,&precise),"Diagnostic float target");
    sparse_light::recover::Image pixel,stages;
    pixel.make(cost,1,1,DXGI_FORMAT_R32_UINT,DXGI_FORMAT_R32_UINT,false,&at);
    stages.make(cost,fieldCount,1,fmt,fmt,true);
    std::vector<uint32_t> floats[2],details[2];
    const UINT x=at%w,y=at/w;
    const D3D11_BOX box{x,y,0,x+1,y+1,1};
    bool verified=true;
    for(unsigned k=0;k<2;++k) {
        const auto arm=k?Continue:Split;
        const float clear[4]{-1,-1,-1,-1};
        ctx->ClearRenderTargetView(precise.Get(),clear);
        probe.floatTarget=precise.Get();
        source.reset(ctx,target);probe.begin(arm);draw();
        probe.floatTarget=nullptr;
        ctx->CopySubresourceRegion(point.Get(),0,0,0,0,large.Get(),0,&box);
        floats[k]=cost.image(point.Get());
        auto ps=instrument(cost.device.Get(),(probe.path&1)!=0,k!=0);
        ctx->ClearUnorderedAccessViewFloat(stages.write.Get(),clear);
        probe.inspect=ps.Get();probe.stages=stages.write.Get();probe.pixel=pixel.view.Get();
        source.reset(ctx,target);probe.begin(arm);draw();
        probe.inspect=nullptr;probe.stages=nullptr;probe.pixel=nullptr;
        details[k]=cost.image(stages.tex.Get());
        const auto rgba=cost.image(target.color.Get())[at];
        const auto expected=k?candidate:original;
        const bool match=std::equal(floats[k].begin(),floats[k].end(),details[k].end()-4);
        verified&=match && rgba==expected && value(floats[k][3])==1;
        std::fprintf(stderr,"Pose %u (%u,%u) %s float %.10g %.10g %.10g %.10g, traced exact float %u "
                     "RGBA %08x/%08x\n",id,x,y,names[arm],value(floats[k][0]),value(floats[k][1]),
                     value(floats[k][2]),value(floats[k][3]),unsigned(match),expected,rgba);
    }
    std::fprintf(stderr,"Pose %u trace verified %u. Split / continuation stage values (* changed)\n",id,unsigned(verified));
    for(UINT i=0;i<fieldCount;++i) {
        auto* a=details[0].data()+4*i;
        auto* b=details[1].data()+4*i;
        std::fprintf(stderr,"%c%s %.10g %.10g %.10g %.10g / %.10g %.10g %.10g %.10g\n",
                    std::equal(a,a+4,b)?' ':'*',fields[i],value(a[0]),value(a[1]),value(a[2]),value(a[3]),
                    value(b[0]),value(b[1]),value(b[2]),value(b[3]));
    }
}

// Deliberately vary only the current eye's native RGB bytes. These are
// synthetic sensitivity tests against the same warmed scene and the
// same prior light. No timing or scene-rate claim comes from this sweep.
template<class Harness,class Draw>
bool varyMaterials(Harness& cost,UINT id,UINT w,UINT h,const sparse_light::Pixels& base,Probe& probe,
                   sparse_light::recover::Upload& source,Target& target,residual_light::Probe& depthRead,Draw& draw) {
    constexpr const char* variants[]{"lowbit","chroma","dark","white","black","checker","noise"};
    auto* ctx=cost.ctx.Get();
    std::vector<uint32_t> colors=base.c;
    bool ok=true;
    for(unsigned phase=0;phase<sizeof(variants)/sizeof(*variants);++phase) {
        uint32_t seed=0x912af34bu;
        for(UINT i=0;i<w*h;++i) {
            uint32_t c=base.c[i],v{};
            switch(phase) {
            case 0:v=c^0x10101u;break;
            case 1:v=((c&255u)<<16)|(c&0xff00u)|((c>>16)&255u);break;
            case 2:v=(c&0xfefefeu)>>1;break;
            case 3:v=0xffffffu;break;
            case 4:v=0;break;
            case 5:v=((i%w)^(i/w))&1u?0xf020c0u:0x10d040u;break;
            default:seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;v=seed;break;
            }
            colors[i]=(c&0xff000000u)|(v&0xffffffu);
        }
        ctx->UpdateSubresource(source.color.tex.Get(),0,nullptr,colors.data(),4*w,0);
        std::vector<uint32_t> control,split,depth,owner;
        std::vector<uint16_t> binary,previous;
        UINT badZ=0,badMask=0,badOwner=0;
        ColorDifference first,second,final;
        for(unsigned a=0;a<3;++a) {
            source.reset(ctx,target);probe.begin(Arm(a),true);draw();cost.finish();
            auto rgba=cost.image(target.color.Get()),z=cost.image(target.z.Get());
            auto mask=depthRead.readDepth(cost,w,h);
            ComPtr<ID3D11Texture2D> tex;
            check(probe.owners.As(&tex),"Material diagnostic owners");
            auto labels=cost.image(tex.Get());
            if(!a) {
                control=std::move(rgba);depth=std::move(z);owner=std::move(labels);binary=std::move(mask);
                continue;
            }
            for(UINT i=0;i<w*h;++i) {
                badZ+=z[i]!=depth[i];badOwner+=labels[i]!=owner[i];
                badMask+=(mask[i]==route?0:mask[i])!=binary[i] || (a==Continue && mask[i]!=previous[i]);
                if(a==Split)first.add(control[i],rgba[i]);
                else {
                    if(!second.count && split[i]!=rgba[i])
                        std::fprintf(stderr,"Pose %u %s split/continue (%u,%u) %08x/%08x\n",id,variants[phase],
                                     i%w,i/w,split[i],rgba[i]);
                    second.add(split[i],rgba[i]);final.add(control[i],rgba[i]);
                }
            }
            if(a==Split) {split=std::move(rgba);previous=std::move(mask);}
        }
        std::fprintf(stderr,"Pose %u material %s first %u split_to_continue %u full %u max_rgba %u %u %u %u "
                     "bad_z %u bad_mask %u bad_owner %u\n",id,variants[phase],first.count,second.count,final.count,
                     final.peak[0],final.peak[1],final.peak[2],final.peak[3],badZ,badMask,badOwner);
        ok&=!first.count && !second.count && !final.count && !badZ && !badMask && !badOwner;
    }
    ctx->UpdateSubresource(source.color.tex.Get(),0,nullptr,base.c.data(),4*w,0);
    return ok;
}
