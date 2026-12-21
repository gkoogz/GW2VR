#pragma once
#ifdef GW2VR_FRAME_AUDIT
#include <d3d11.h>
#include <wrl/client.h>
#include <string>
#include <unordered_map>
#include <cstdio>

namespace vr::audit {
// Only in the simulated headset. Identify how a draw feeds its vertex
// shader without exporting shader contents, addresses or vertex data.
// The caller serializes all lookups with the normal creation registry.
class InputSurvey {
    const bool enabled_=GetFileAttributesA(GW2VR_AUDIT_DIR "input-survey")!=INVALID_FILE_ATTRIBUTES;
    struct Layout {
        UINT vertices{},instances{},zeroStep{},other{};
    };
    std::unordered_map<ID3D11InputLayout*,Layout> layouts_;
    std::unordered_map<ID3D11VertexShader*,uint64_t> programs_;
    std::string rows_;
    unsigned sequence_{};
public:
    void program(ID3D11VertexShader* vs,const void* data,size_t n) noexcept {
        if(!enabled_ || !vs || !data || !n || n>(1u<<20) || programs_.size()>=8192) return;
        uint64_t id=14695981039346656037ull;
        const auto* bytes=static_cast<const unsigned char*>(data);
        for(size_t i=0;i<n;++i) id=(id^bytes[i])*1099511628211ull;
        try {programs_[vs]=id;} catch(...) {}
    }
    void layout(ID3D11InputLayout* object,const D3D11_INPUT_ELEMENT_DESC* d,UINT n) noexcept {
        if(!enabled_ || layouts_.size()>=8192) return;
        Layout l{};
        for(unsigned i=0;i<n;++i) {
            const auto& a=d[i];
            if(a.InputSlot>=32) continue;
            auto& mask=a.InputSlotClass==D3D11_INPUT_PER_VERTEX_DATA?l.vertices:
                       a.InstanceDataStepRate==1?l.instances:!a.InstanceDataStepRate?l.zeroStep:l.other;
            mask|=1u<<a.InputSlot;
        }
        try {layouts_[object]=l;} catch(...) {}
    }
    void draw(unsigned seq,ID3D11DeviceContext* c,ID3D11VertexShader* vs,ID3D11InputLayout* input,
              UINT copies,UINT count) noexcept {
        if(!enabled_ || (seq!=1 && seq!=4 && seq!=40 && seq!=85 && seq!=140 && seq!=180)) return;
        if(seq!=sequence_) {
            rows_.clear();
            sequence_=seq;
        }
        if(rows_.size()>=256u<<10) return;
        const auto li=layouts_.find(input);
        const Layout l=li==layouts_.end()?Layout{}:li->second;
        const auto pi=programs_.find(vs);
        UINT strides[3]{},offsets[3]{};
        ID3D11Buffer* vb[3]{};
        c->IAGetVertexBuffers(0,3,vb,strides,offsets);
        for(auto* item:vb) if(item) item->Release();
        Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
        c->VSGetShaderResources(3,1,&view);
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        D3D11_TEXTURE2D_DESC td{};
        if(view) {
            view->GetDesc(&srv);
            Microsoft::WRL::ComPtr<ID3D11Resource> r;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
            view->GetResource(&r);
            if(r && SUCCEEDED(r.As(&tex))) tex->GetDesc(&td);
        }
        char line[200];
        const auto n=std::snprintf(line,sizeof line,"%u %016llx %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u %u\n",
            seq,pi==programs_.end()?0ull:pi->second,count,copies,l.vertices,l.instances,l.zeroStep,l.other,
            strides[0],strides[1],strides[2],unsigned(srv.ViewDimension),unsigned(srv.Format),
            td.Width,td.Height,td.ArraySize,td.MipLevels,td.BindFlags,unsigned(td.Usage));
        if(n>0 && size_t(n)<sizeof line) try {rows_.append(line,n);} catch(...) {}
    }
    void flush() noexcept {
        if(rows_.empty()) return;
        FILE* fp=nullptr;
        if(!fopen_s(&fp,GW2VR_AUDIT_DIR "input-survey.tsv","a") && fp) {
            std::fwrite(rows_.data(),1,rows_.size(),fp);
            std::fclose(fp);
        }
        rows_.clear();
    }
};
}
#endif
