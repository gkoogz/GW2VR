// Isolated exercise of the local recorder. No game or captured files.
#include "TestDevice.h"
#include "WindowShapes.h"
#include <stdexcept>
#include <thread>

namespace vr::audit {
struct WindowShapeTest {
    static void arm(WindowShapes& shapes) {
        if(fopen_s(&shapes.file_,"NUL","wb") || !shapes.file_)throw std::runtime_error("No test sink");
        shapes.armed_=true;shapes.left_=WindowShapes::budget;shapes.serial_=0;
    }
    static void run(bool warp) {
        float words[]{.25f,NAN,-INFINITY,100001.f};
        if(WindowShapes::word(words,sizeof(words),0)!=.25f || WindowShapes::word(words,4,1)!=0 ||
           WindowShapes::word(words,1024,0)!=0 || WindowShapes::word(words,sizeof(words),1)!=100000 ||
           WindowShapes::word(words,sizeof(words),2)!=100000 || WindowShapes::word(words,sizeof(words),3)!=100000)
            throw std::runtime_error("Missing and rejected transforms merged");
        Microsoft::WRL::ComPtr<ID3D11Device> device;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
        if(!test::create(warp,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&device,&ctx))
            throw std::runtime_error("Missing single-threaded test device");
        WindowShapes shapes;
        D3D11_BUFFER_DESC desc{};desc.ByteWidth=176;desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        Microsoft::WRL::ComPtr<ID3D11Buffer> constants;
        if(FAILED(device->CreateBuffer(&desc,nullptr,&constants)))throw std::runtime_error("Missing test constants");
        ctx->VSSetConstantBuffers(0,1,constants.GetAddressOf());
        D3D11_RASTERIZER_DESC clip{};
        clip.CullMode=D3D11_CULL_NONE;clip.FillMode=D3D11_FILL_SOLID;clip.ScissorEnable=TRUE;
        Microsoft::WRL::ComPtr<ID3D11RasterizerState> state;
        if(FAILED(device->CreateRasterizerState(&clip,&state)))throw std::runtime_error("Missing test rasterizer");
        ctx->RSSetScissorRects(0,nullptr);
        WindowCopies game;
        if(!shapes.retire(game))throw std::runtime_error("Empty retirement");
        for(unsigned pass=0;pass!=8;++pass) {
            ctx->RSSetState(pass%2?state.Get():nullptr);
            arm(shapes);
            shapes.draw(ctx.Get(),3,6); // a late draw, before the fresh boundary
            if(shapes.writing_ || game.owner)throw std::runtime_error("Prior run still armed");
            shapes.boundary(game,ctx.Get(),4,false);
            shapes.draw(ctx.Get(),3,6);
            if(!game.staging || !shapes.writing_ || shapes.count_!=1 || shapes.rows_[0].cb!=desc.ByteWidth)
                throw std::runtime_error("No queued copy");
            if(bool(shapes.rows_[0].scissor)!=bool(pass%2))
                throw std::runtime_error("Enabled empty scissor became a full viewport");
            if(pass&1)shapes.boundary(game,ctx.Get(),5,false);
            else if(pass&4) {
                shapes.cancelSpan();
                shapes.draw(ctx.Get(),3,6);
                if(shapes.count_!=1 || shapes.closed_ || !shapes.armed_)
                    throw std::runtime_error("Invalid sample continued across a rebuild");
            }
            bool retiredElsewhere=false;
            std::thread xr([&]{
                if(pass&2)shapes.disarm(); // stop in a draw list, before file close
                else shapes.close();      // no stop event
                retiredElsewhere=shapes.retire(game);
            });
            xr.join();
            if(retiredElsewhere || !game.staging || !game.context || game.owner!=GetCurrentThreadId())
                throw std::runtime_error("XR released game D3D bindings during close");
            shapes.tick_=GetTickCount()-261u; // let the normal sampling interval expire
            shapes.draw(ctx.Get(),3,6);
            shapes.boundary(game,ctx.Get(),5,false);
            shapes.boundary(game,ctx.Get(),4,false);
            if(shapes.count_!=1 || shapes.serial_!=1)throw std::runtime_error("Late callback sampled a stopped run");
            if(pass&4)shapes.retire(game); // render owner can arrive before final file close
            std::thread late([&]{shapes.close();shapes.close();});late.join();
            if(!shapes.retire(game) || game.owner || game.context || game.staging || shapes.file_ || shapes.inside_)
                throw std::runtime_error("Render owner did not finish retiring");
        }
        ctx->ClearState();ctx->Flush();
        std::printf("Window recorder: 8 shutdown orders, no foreign releases, owner cleared both objects.\n");
    }
};
}

int main(int argc,char** argv) try {
    vr::audit::WindowShapeTest::run(vr::test::software(argc,argv));
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"Recorder check failed: %s\n",e.what());
    return 1;
}
