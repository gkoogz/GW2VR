#pragma once
#include <d3d11.h>
#include <dxgi1_4.h>
#include <psapi.h>
#include <wrl/client.h>
#include <cstdint>
#include <cstdio>

namespace vr {
// A periodic snapshot of this process and the OS commit limit. No GPU
// synchronization, mapped textures, sensor drivers, worker or history.
// The adapter budget is for this process, not installed video memory.
struct SessionResources {
    int64_t privateMiB=-1,residentMiB=-1,commitMiB=-1,limitMiB=-1;
    int64_t localMiB=-1,budgetMiB=-1,handles=-1,availableMiB=-1;
    HRESULT deviceStatus=E_NOINTERFACE;

    static SessionResources read(ID3D11Device* device) noexcept {
        using Microsoft::WRL::ComPtr;
        SessionResources r;
        DWORD count{};
        if(GetProcessHandleCount(GetCurrentProcess(),&count)) r.handles=count;
        PROCESS_MEMORY_COUNTERS_EX mem{};
        mem.cb=sizeof(mem);
        if(GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&mem),sizeof(mem))) {
            r.privateMiB=int64_t(mem.PrivateUsage>>20);
            r.residentMiB=int64_t(mem.WorkingSetSize>>20);
        }
        PERFORMANCE_INFORMATION perf{};
        if(GetPerformanceInfo(&perf,sizeof(perf))) {
            r.commitMiB=int64_t(perf.CommitTotal*perf.PageSize>>20);
            r.limitMiB=int64_t(perf.CommitLimit*perf.PageSize>>20);
            r.availableMiB=int64_t(perf.PhysicalAvailable*perf.PageSize>>20);
        }
        if(!device) return r;
        r.deviceStatus=device->GetDeviceRemovedReason();
        if(FAILED(r.deviceStatus)) return r;
        ComPtr<IDXGIDevice> dxgi;
        ComPtr<IDXGIAdapter> base;
        ComPtr<IDXGIAdapter3> adapter;
        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if(SUCCEEDED(device->QueryInterface(IID_PPV_ARGS(&dxgi))) &&
           SUCCEEDED(dxgi->GetAdapter(&base)) && SUCCEEDED(base.As(&adapter)) &&
           SUCCEEDED(adapter->QueryVideoMemoryInfo(0,DXGI_MEMORY_SEGMENT_GROUP_LOCAL,&info)) && info.Budget) {
            r.localMiB=int64_t(info.CurrentUsage>>20);
            r.budgetMiB=int64_t(info.Budget>>20);
        }
        return r;
    }
    void report(char* out,size_t n) const noexcept {
        std::snprintf(out,n,"VR resources (MiB). Process private %lld, resident %lld, handles %lld, adapter local %lld / budget %lld, system commit %lld / limit %lld, D3D %08lX. -1 unavailable.",
                      privateMiB,residentMiB,handles,localMiB,budgetMiB,commitMiB,limitMiB,
                      static_cast<unsigned long>(deviceStatus));
    }
};
} // namespace vr
