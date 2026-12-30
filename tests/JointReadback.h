#pragma once
#include "JointMotion.h"
#include "MeshResidency.h"
#include <wrl/client.h>

namespace vr {
// Producer only. The game already owns these immutable bytes. Never
// change how a mesh is rendered or moved to the second device in order
// to inspect it. One outstanding request, no busy loop, no flush and
// no retry after rejection. Staging memory is private to this device.
class JointReadback {
public:
    struct Range {
        unsigned vb{},ib{},stride{},offset{},size{};
        static constexpr unsigned maxVertices=2u<<20,maxIndices=65536;
        static constexpr unsigned capacity=maxVertices+4*maxIndices;
        unsigned indices() const noexcept {return (vb+3u)&~3u;}
        bool valid() const noexcept {
            return vb && vb<=maxVertices && stride && stride<=256 && !(vb%stride) &&
                   offset<stride && stride-offset>=4 && ib && (size==2 || size==4) &&
                   ib<=maxIndices*size && !(ib%(3*size)) && indices()+ib<=capacity;
        }
        unsigned mask(const uint8_t* data) const noexcept {
            if(!data || !valid())return 0;
            const auto* first=data+indices();
            const unsigned vertices=vb/stride;
            unsigned used=0;
            for(unsigned i=0;i<ib;i+=size) {
                uint32_t index=0;
                std::memcpy(&index,first+i,size);
                if(index>=vertices)return 0;
                const auto* skin=data+index*stride+offset;
                // Never depend on whether a weight happens to be zero.
                for(unsigned j=0;j<4;++j) {
                    if(skin[j]>=32)return 0;
                    used|=1u<<skin[j];
                }
            }
            return used;
        }
    };
    static unsigned offset(const Snapshot& s) noexcept {
        unsigned found=UINT_MAX;
        for(const auto& a:s.layout) {
            if(_stricmp(a.semantic.c_str(),"BLENDINDICES"))continue;
            if(found!=UINT_MAX || a.index || a.slot || a.step || a.offset>=s.stride ||
               s.stride-a.offset<4 || a.format!=DXGI_FORMAT_R8G8B8A8_UINT)return UINT_MAX;
            found=a.offset;
        }
        return found;
    }
private:
    Microsoft::WRL::ComPtr<ID3D11Buffer> buffer_;
    std::shared_ptr<JointCertificate> active_;
    std::weak_ptr<MeshRange> mesh_;
    JointAddress address_{};
    Range range_{};
    bool submitted_{};
public:
    bool busy() const noexcept {return bool(active_);}
    void reset() noexcept {
        buffer_.Reset();
        active_.reset();
        mesh_.reset();
        submitted_=false;
    }
    void scene() noexcept {submitted_=false;}
    // The original vertex and index range must be resident and live
    // again. A new owner still needs its own unique binding and clock.
    // In particular, never recover the previous shader's palette rows.
    static bool restore(const Snapshot& s,JointCertificate& key,UINT bytes) noexcept {
        if(!reuseJointSet() || !s.reuseMesh || !s.meshRange || !s.meshRange->jointSet ||
           !s.meshRange->ready.load(std::memory_order_acquire) || !s.vs || !s.vs->joints ||
           !s.meshRange->topology || s.meshRange->topology->stride!=s.stride ||
           s.singlePlacement || s.instanceStride || s.instanceCount!=1 ||
           s.splitVertices || s.vertexSample || s.surfaceOnly || s.transientGeometry ||
           s.overlay!=OverlayBlend::None || bytes%16 || s.vs->joints.rows>bytes/16 ||
           s.meshRange->jointOffset!=offset(s) || key.known())return false;
        key.publish(s.vs->joints,s.meshRange->jointSet);
#ifdef GW2VR_MOTION_AUDIT
        if(key.bones())audit::restoredJoints.fetch_add(1,std::memory_order_relaxed);
#endif
        return true;
    }
    void offer(ID3D11DeviceContext* c,const std::shared_ptr<JointCertificate>& key,const Snapshot& s,
               ID3D11Buffer* vb,UINT firstV,UINT bytesV,ID3D11Buffer* ib,UINT firstI,UINT bytesI,
               UINT width,UINT constants) noexcept {
        if(active_ || submitted_ || !key || !key->needed() || !c || !vb || !ib)return;
        const Range range{bytesV,bytesI,s.stride,offset(s),width};
        if(!s.vs || !s.vs->joints || constants%16 || s.vs->joints.rows>constants/16 ||
           !range.valid() || s.singlePlacement || s.instanceStride || s.instanceCount!=1 ||
           s.splitVertices || s.vertexSample || s.surfaceOnly || s.transientGeometry ||
           s.overlay!=OverlayBlend::None) {key->publish({});return;}
        D3D11_BUFFER_DESC v{},i{};
        vb->GetDesc(&v);ib->GetDesc(&i);
        if(v.Usage!=D3D11_USAGE_IMMUTABLE || i.Usage!=D3D11_USAGE_IMMUTABLE ||
           v.MiscFlags || i.MiscFlags || v.CPUAccessFlags || i.CPUAccessFlags ||
           uint64_t(firstV)+bytesV>v.ByteWidth || uint64_t(firstI)+bytesI>i.ByteWidth) {
            key->publish({});return;
        }
        submitted_=true;
        if(!buffer_) {
            Microsoft::WRL::ComPtr<ID3D11Device> device;
            c->GetDevice(&device);
            D3D11_BUFFER_DESC desc{};
            desc.ByteWidth=Range::capacity;
            desc.Usage=D3D11_USAGE_STAGING;
            desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(!device || FAILED(device->CreateBuffer(&desc,nullptr,&buffer_))) {
                key->publish({});return;
            }
        }
        const D3D11_BOX vertices{firstV,0,0,firstV+bytesV,1,1};
        const D3D11_BOX indices{firstI,0,0,firstI+bytesI,1,1};
        c->CopySubresourceRegion(buffer_.Get(),0,0,0,0,vb,0,&vertices);
        c->CopySubresourceRegion(buffer_.Get(),0,range.indices(),0,0,ib,0,&indices);
        range_=range;
        if(reuseJointSet())mesh_=s.meshRange;
        address_=s.vs->joints;
        active_=key;
    }
    void poll(ID3D11DeviceContext* c) noexcept {
        if(!active_ || !c)return;
        D3D11_MAPPED_SUBRESOURCE data{};
        const auto hr=c->Map(buffer_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&data);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return;
        unsigned mask=0;
        if(SUCCEEDED(hr)) {
            mask=range_.mask(static_cast<const uint8_t*>(data.pData));
            c->Unmap(buffer_.Get(),0);
        }
        active_->publish(address_,mask);
        if(mask && active_->bones()==mask)if(auto mesh=mesh_.lock()) {
            mesh->jointOffset=range_.offset;
            mesh->jointSet=mask;
        }
        mesh_.reset();
        active_.reset();
    }
};
} // namespace vr
