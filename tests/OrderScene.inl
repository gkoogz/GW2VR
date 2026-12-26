// Included by LabTests.cpp. The basic unlit panel tests OpenXR error handling.
// To take a real image late we also need a separated, graded world, as in GW2.
namespace orderScene {
using Picture=std::array<std::vector<uint8_t>,2>;
std::mutex lock;
Picture latest;
int token[2]{};

void read(unsigned eye,const uint8_t* p,unsigned width,unsigned height,unsigned pitch) noexcept {
    std::lock_guard guard(lock);
    const int now=fake::currentToken();
    if(now==token[eye])return;
    token[eye]=now;
    auto& out=latest[eye];
    out.resize(size_t(width)*height*4);
    for(unsigned y=0;y<height;++y)
        std::memcpy(out.data()+size_t(y)*width*4,p+size_t(y)*pitch,width*4);
}
Picture both(Session& xr) {
    auto frame=observe(xr);
    std::lock_guard guard(lock);
    expect(frame.token==token[0] && frame.token==token[1] && !latest[0].empty() &&
           latest[0]!=latest[1] && frame.changed>.001f,"Missing lit stereo pair");
    return latest;
}

void publish(ID3D11Device* device,ID3D11DeviceContext* ctx,FramePublisher& scene,FramePublisher& effects,
             const Sample& source) {
    const auto texture=[](ID3D11ShaderResourceView* view) {
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Texture2D> target;
        view->GetResource(&resource);
        check(resource.As(&target),"Reference image type");
        return target;
    };
    const auto color=texture(source.world.Get()),depth=texture(source.depth.Get());
    auto batch=panel(source.info.lens,1,1.f);
    batch->camera=source.info.camera;
    expect(scene.capture(ctx,color.Get(),depth.Get(),source.info,batch->matched) &&
           effects.capture(ctx,color.Get(),color.Get(),source.info,batch->fx,true),
           "The reference color, depth and transparent pass were not sent");
    // Import takes the shared textures without waiting. Publish only after the
    // producer fence, like a completed game's capture.
    D3D11_QUERY_DESC desc{D3D11_QUERY_EVENT,0};
    ComPtr<ID3D11Query> done;
    check(device->CreateQuery(&desc,&done),"Reference capture fence");
    ctx->End(done.Get());
    ctx->Flush();
    const auto end=GetTickCount64()+5000;
    HRESULT hr;
    while((hr=ctx->GetData(done.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH))==S_FALSE) {
        expect(GetTickCount64()<end,"Reference capture timed out");
        Sleep(1);
    }
    check(hr,"Reference capture failed");
    batch->time=GetTickCount64();
    publishBatch(std::move(batch));
}

void run(ID3D11Device* device,ID3D11DeviceContext* ctx) {
    const auto id=adapterId(device);
    fake::reset(id);
    fake::observePixels(read);
    ReferenceFrame world;
    world.init(device,ctx);
    FramePublisher scene,effects;
    Settings settings;
    settings.staticSource=settings.immersive=true;
    settings.adaptiveWorld=settings.hud=settings.cursor=settings.worldCursor=settings.menus=false;
    expect(LiveSwitch::set("late-alternate",false) && LiveSwitch::set("late-image",false),"Order switches missing");
    Session xr;
    xr.start(id,settings);
    waitFor(xr,[&]{return xr.capturing();},"Order session did not start");
    waitFor(xr,[&]{return world.submit(ctx,xr.bridge);},"Reference world not received");
    lab::show=true;
    lab::discard=false;
    xr.selectGeometry(true);
    publish(device,ctx,scene,effects,world.sample());
    auto completed=[&](bool late) {
        auto& pairs=late?LateImage::testLatePairs:LateImage::testEarlyPairs;
        const auto before=pairs.load();
        waitFor(xr,[&]{return pairs>=before+3 && lab::shown==1 && lab::hasLighting;},
                late?"Both eyes did not acquire late":"Both eyes did not return to ordinary acquisition");
    };
    completed(false);
    // The opening room blends away over several pairs. Establish that two
    // ordinary submissions are identical before judging another order.
    const auto clearAt=GetTickCount64()+VrStage::fadeMs;
    waitFor(xr,[&]{return GetTickCount64()>=clearAt;},"Opening room did not clear");
    completed(false);
    const auto original=both(xr);
    expect(both(xr)==original,"Ordinary acquisition changed a pixel at a fixed pose");
    fake::holdImages(3);
    LiveSwitch::set("late-image",true);
    completed(true);
    expect(both(xr)==original,"Delayed acquisition changed a pixel");
    fake::repeatImage(true);
    fake::refreshEvery(14);
    completed(true);
    expect(both(xr)==original,"Reused headset image changed a pixel");
    LiveSwitch::set("late-image",false);
    completed(false);
    expect(both(xr)==original,"Switching back changed a pixel");
    // A fixed late order is deliberately inhibited with dynamic resolution.
    settings.adaptiveWorld=true;
    xr.configure(settings);
    LiveSwitch::set("late-image",true);
    completed(false);
    expect(!LateImage::late() && !LateImage::failed(),"A forced late order bypassed dynamic resolution");
    lab::discard=true;
    waitFor(xr,[]{return lab::retired && !lab::shown;},"Lit order test did not retire its scene");
    xr.requestStop();
    xr.join();
    expect(!xr.status().error && fake::valid() && fake::clean(),"Order session did not shut down cleanly");
    std::printf("PASS: %u early, %u late pairs. Both eyes match across %zu bytes.\n",
                LateImage::testEarlyPairs.load(),LateImage::testLatePairs.load(),original[0].size()+original[1].size());
}
} // namespace orderScene
