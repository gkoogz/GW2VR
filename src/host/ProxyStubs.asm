; One jump per forwarded name. Their signatures are partly undocumented, so no
; argument may be touched. The first use of a name looks up its address.
extern gw2vrResolve:proc
extern gw2vrSlots:qword
.code
first proc private frame
    sub rsp,88h
    .allocstack 88h
    .endprolog
    mov [rsp+20h],rcx
    mov [rsp+28h],rdx
    mov [rsp+30h],r8
    mov [rsp+38h],r9
    movaps [rsp+40h],xmm0
    movaps [rsp+50h],xmm1
    movaps [rsp+60h],xmm2
    movaps [rsp+70h],xmm3
    mov ecx,eax
    call gw2vrResolve
    mov rcx,[rsp+20h]
    mov rdx,[rsp+28h]
    mov r8,[rsp+30h]
    mov r9,[rsp+38h]
    movaps xmm0,[rsp+40h]
    movaps xmm1,[rsp+50h]
    movaps xmm2,[rsp+60h]
    movaps xmm3,[rsp+70h]
    add rsp,88h
    jmp rax
first endp
pass macro name,index
name proc
    mov rax,gw2vrSlots[index*8]
    test rax,rax
    jz @F
    jmp rax
@@: mov eax,index
    jmp first
name endp
endm
pass stub_ApplyCompatResolutionQuirking,0
pass stub_CompatString,1
pass stub_CompatValue,2
pass stub_DXGIDumpJournal,3
pass stub_PIXBeginCapture,4
pass stub_PIXEndCapture,5
pass stub_PIXGetCaptureState,6
pass stub_SetAppCompatStringPointer,7
pass stub_UpdateHMDEmulationStatus,8
pass stub_DXGID3D10CreateDevice,12
pass stub_DXGID3D10CreateLayeredDevice,13
pass stub_DXGID3D10GetLayeredDeviceSize,14
pass stub_DXGID3D10RegisterLayers,15
pass stub_DXGIReportAdapterConfiguration,18
pass stub_DXGIDisableVBlankVirtualization,19
pass stub_CreateDirect3D11DeviceFromDXGIDevice,20
pass stub_CreateDirect3D11SurfaceFromDXGISurface,21
pass stub_D3D11CoreCreateDevice,22
pass stub_D3D11CoreCreateLayeredDevice,23
pass stub_D3D11CoreGetLayeredDeviceSize,24
pass stub_D3D11CoreRegisterLayers,25
pass stub_D3D11CreateDeviceForD3D12,28
pass stub_D3D11On12CreateDevice,29
pass stub_D3DKMTCloseAdapter,30
pass stub_D3DKMTCreateAllocation,31
pass stub_D3DKMTCreateContext,32
pass stub_D3DKMTCreateDevice,33
pass stub_D3DKMTCreateSynchronizationObject,34
pass stub_D3DKMTDestroyAllocation,35
pass stub_D3DKMTDestroyContext,36
pass stub_D3DKMTDestroyDevice,37
pass stub_D3DKMTDestroySynchronizationObject,38
pass stub_D3DKMTEscape,39
pass stub_D3DKMTGetContextSchedulingPriority,40
pass stub_D3DKMTGetDeviceState,41
pass stub_D3DKMTGetDisplayModeList,42
pass stub_D3DKMTGetMultisampleMethodList,43
pass stub_D3DKMTGetRuntimeData,44
pass stub_D3DKMTGetSharedPrimaryHandle,45
pass stub_D3DKMTLock,46
pass stub_D3DKMTOpenAdapterFromHdc,47
pass stub_D3DKMTOpenResource,48
pass stub_D3DKMTPresent,49
pass stub_D3DKMTQueryAdapterInfo,50
pass stub_D3DKMTQueryAllocationResidency,51
pass stub_D3DKMTQueryResourceInfo,52
pass stub_D3DKMTRender,53
pass stub_D3DKMTSetAllocationPriority,54
pass stub_D3DKMTSetContextSchedulingPriority,55
pass stub_D3DKMTSetDisplayMode,56
pass stub_D3DKMTSetDisplayPrivateDriverFormat,57
pass stub_D3DKMTSetGammaRamp,58
pass stub_D3DKMTSetVidPnSourceOwner,59
pass stub_D3DKMTSignalSynchronizationObject,60
pass stub_D3DKMTUnlock,61
pass stub_D3DKMTWaitForSynchronizationObject,62
pass stub_D3DKMTWaitForVerticalBlankEvent,63
pass stub_D3DPerformance_BeginEvent,64
pass stub_D3DPerformance_EndEvent,65
pass stub_D3DPerformance_GetStatus,66
pass stub_D3DPerformance_SetMarker,67
pass stub_EnableFeatureLevelUpgrade,68
pass stub_OpenAdapter10,69
pass stub_OpenAdapter10_2,70
@ordinal_stubs@
end
