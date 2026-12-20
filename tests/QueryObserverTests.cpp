#include "QueryObserver.h"
#include <iostream>
#include <stdexcept>
using Microsoft::WRL::ComPtr;
using namespace queryobserver;
namespace {
unsigned ends{}, sets{};
BOOL lastValue{};
void STDMETHODCALLTYPE forwardEnd(Context* c,ID3D11Asynchronous* a) {
    ++ends;
    c->End(a);
}
void STDMETHODCALLTYPE forwardSet(Context* c,ID3D11Predicate* a,BOOL val) {
    ++sets;
    lastValue=val;
    c->SetPredication(a,val);
}
void require(bool b){if(!b)throw std::runtime_error("D3D11 query tracking regression");}
}
int main() try {
    ComPtr<ID3D11Device> dev;
    ComPtr<Context> ctx;
    require(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
        &dev,nullptr,&ctx)));
    // Confirm SDK vtable positions by using them as dispatch functions on
    // the isolated test device without installing any interception.
    auto table=*reinterpret_cast<void***>(ctx.Get());
    auto finish=reinterpret_cast<EndFn>(table[28]);
    auto test=reinterpret_cast<SetFn>(table[30]);
    ComPtr<ID3D11Query> q,ev;
    ComPtr<ID3D11Predicate> p;
    D3D11_QUERY_DESC desc{D3D11_QUERY_OCCLUSION,0};
    require(SUCCEEDED(dev->CreateQuery(&desc,&q)));
    desc.Query=D3D11_QUERY_OCCLUSION_PREDICATE;
    require(SUCCEEDED(dev->CreatePredicate(&desc,&p)));
    desc.Query=D3D11_QUERY_EVENT;
    require(SUCCEEDED(dev->CreateQuery(&desc,&ev)));
    finish(ctx.Get(),ev.Get());
    test(ctx.Get(),nullptr,FALSE);
    start(ctx.Get());
    endOriginal=&forwardEnd;
    setOriginal=&forwardSet;
    ctx->Begin(q.Get());
    queryobserver::end(ctx.Get(),q.Get());
    ctx->Begin(p.Get());
    queryobserver::end(ctx.Get(),p.Get());
    queryobserver::end(ctx.Get(),ev.Get());
    queryobserver::set(ctx.Get(),p.Get(),TRUE);
    require(lastValue && bound==1);
    queryobserver::set(ctx.Get(),nullptr,FALSE);
    stop();
    queryobserver::end(ctx.Get(),ev.Get());
    require(queries==3 && occlusion==1 && predicates==1 && unbound==1 && !lastValue && ends==4 && sets==2);
    std::cout<<report()<<"\n";
    return 0;
} catch(const std::exception& e) {std::cerr<<e.what();return 1;}
