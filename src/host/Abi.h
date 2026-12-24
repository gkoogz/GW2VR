#pragma once
// The table of functions that a host hands to the add-on, declared by us.
// Its layout is fixed: the Good Render binary reads the same table, so every
// offset below is checked. GW2VR fills it itself in src/host/Host.cpp.
//
// The guard matches the older header some tests still include. Both describe
// the same bytes (HostAbiTests compares them), so whichever comes first wins.
#include <windows.h>
#include <cstddef>
#include <cstdint>
#ifndef NEXUS_H
#define NEXUS_H
#define NEXUS_API_VERSION 6
#define DL_NEXUS_LINK "DL_NEXUS_LINK"
#define DL_MUMBLE_LINK "DL_MUMBLE_LINK"
#define DL_MUMBLE_LINK_IDENTITY "DL_MUMBLE_LINK_IDENTITY"

enum ERenderType { RT_PreRender, RT_Render, RT_PostRender, RT_OptionsRender };
enum EMHStatus { MH_UNKNOWN=-1, MH_OK=0, MH_ERROR_ALREADY_INITIALIZED, MH_ERROR_NOT_INITIALIZED,
    MH_ERROR_ALREADY_CREATED, MH_ERROR_NOT_CREATED, MH_ERROR_ENABLED, MH_ERROR_DISABLED,
    MH_ERROR_NOT_EXECUTABLE, MH_ERROR_UNSUPPORTED_FUNCTION, MH_ERROR_MEMORY_ALLOC,
    MH_ERROR_MEMORY_PROTECT, MH_ERROR_MODULE_NOT_FOUND, MH_ERROR_FUNCTION_NOT_FOUND };
enum ELogLevel { LOGL_CRITICAL=1, LOGL_WARNING, LOGL_INFO, LOGL_DEBUG, LOGL_TRACE };
// Only the game actions that the local test builds press.
enum EGameBinds { GB_MoveForward=0, GB_MoveBackward=1, GB_MoveLeft=2, GB_MoveRight=3,
    GB_MoveTurnLeft=4, GB_MoveTurnRight=5, GB_CameraReverse=16, GB_MapToggle=59 };
enum EAddonFlags { AF_None=0, AF_IsVolatile=1, AF_DisableHotloading=2, AF_LaunchOnly=4 };
enum EUpdateProvider { UP_None, UP_Raidcore, UP_GitHub, UP_Direct, UP_Self };

struct NexusLinkData_t {
    uint32_t Width,Height;
    float Scaling;
    bool IsMoving,IsCameraMoving,IsGameplay;
    void *Font,*FontBig,*FontUI; // ImFont*
};
struct AddonVersion_t { uint16_t Major,Minor,Build,Revision; };

struct AddonAPI_t;
using ADDON_LOAD=void(*)(AddonAPI_t*);
using ADDON_UNLOAD=void(*)();
using GUI_RENDER=void(*)();
using EVENT_CONSUME=void(*)(void*);
// Return 0 when the message is handled and the game must not see it.
using WNDPROC_CALLBACK=UINT(*)(HWND,UINT,WPARAM,LPARAM);
using INPUTBINDS_PROCESS=void(*)(const char* id,bool released);
using WNDPROC_SENDTOGAME=LRESULT(*)(HWND,UINT,WPARAM,LPARAM);

struct AddonDefinition_t {
    uint32_t Signature,APIVersion;
    const char* Name;
    AddonVersion_t Version;
    const char *Author,*Description;
    ADDON_LOAD Load;
    ADDON_UNLOAD Unload;
    EAddonFlags Flags;
    EUpdateProvider Provider;
    const char* UpdateLink;
};

// Members without a signature exist for their place in the table only.
struct AddonAPI_t {
    void *SwapChain,*ImguiContext,*ImguiMalloc,*ImguiFree;
    void (*GUI_Register)(ERenderType,GUI_RENDER);
    void (*GUI_Deregister)(GUI_RENDER);
    void* RequestUpdate;
    void (*Log)(ELogLevel,const char* channel,const char* text);
    void (*GUI_SendAlert)(const char* text);
    void (*GUI_RegisterCloseOnEscape)(const char* window,bool* open);
    void (*GUI_DeregisterCloseOnEscape)(const char* window);
    const char* (*Paths_GetGameDirectory)();
    const char* (*Paths_GetAddonDirectory)(const char* name);
    const char* (*Paths_GetCommonDirectory)();
    EMHStatus (__stdcall* MinHook_Create)(void* target,void* detour,void** original);
    EMHStatus (__stdcall* MinHook_Remove)(void* target);
    EMHStatus (__stdcall* MinHook_Enable)(void* target);
    EMHStatus (__stdcall* MinHook_Disable)(void* target);
    void *Events_Raise,*Events_RaiseNotification,*Events_RaiseTargeted,*Events_RaiseNotificationTargeted;
    void (*Events_Subscribe)(const char* id,EVENT_CONSUME);
    void (*Events_Unsubscribe)(const char* id,EVENT_CONSUME);
    void (*WndProc_Register)(WNDPROC_CALLBACK);
    void (*WndProc_Deregister)(WNDPROC_CALLBACK);
    WNDPROC_SENDTOGAME WndProc_SendToGameOnly;
    void* InputBinds_Invoke;
    void (*InputBinds_RegisterWithString)(const char* id,INPUTBINDS_PROCESS,const char* chord);
    void* InputBinds_RegisterWithStruct;
    void (*InputBinds_Deregister)(const char* id);
    void *GameBinds_PressAsync,*GameBinds_ReleaseAsync;
    void (*GameBinds_InvokeAsync)(EGameBinds,int32_t milliseconds);
    void *GameBinds_Press,*GameBinds_Release;
    bool (*GameBinds_IsBound)(EGameBinds);
    void* (*DataLink_Get)(const char* id);
    void* (*DataLink_Share)(const char* id,uint64_t bytes);
    void* Textures[9];
    void* QuickAccess[5];
    void* Localization[3];
    void* Fonts[6];
};
#endif

namespace gw2vr {
// The bytes Good Render 1.14.1 and older add-on hosts agree on.
#define GW2VR_AT(member,offset) static_assert(offsetof(AddonAPI_t,member)==offset,"host table moved: " #member)
GW2VR_AT(SwapChain,0x0);                    GW2VR_AT(ImguiContext,0x8);
GW2VR_AT(ImguiMalloc,0x10);                 GW2VR_AT(ImguiFree,0x18);
GW2VR_AT(GUI_Register,0x20);                GW2VR_AT(GUI_Deregister,0x28);
GW2VR_AT(RequestUpdate,0x30);               GW2VR_AT(Log,0x38);
GW2VR_AT(GUI_SendAlert,0x40);               GW2VR_AT(GUI_RegisterCloseOnEscape,0x48);
GW2VR_AT(GUI_DeregisterCloseOnEscape,0x50); GW2VR_AT(Paths_GetGameDirectory,0x58);
GW2VR_AT(Paths_GetAddonDirectory,0x60);     GW2VR_AT(Paths_GetCommonDirectory,0x68);
GW2VR_AT(MinHook_Create,0x70);              GW2VR_AT(MinHook_Remove,0x78);
GW2VR_AT(MinHook_Enable,0x80);              GW2VR_AT(MinHook_Disable,0x88);
GW2VR_AT(Events_Raise,0x90);                GW2VR_AT(Events_RaiseNotification,0x98);
GW2VR_AT(Events_RaiseTargeted,0xa0);        GW2VR_AT(Events_RaiseNotificationTargeted,0xa8);
GW2VR_AT(Events_Subscribe,0xb0);            GW2VR_AT(Events_Unsubscribe,0xb8);
GW2VR_AT(WndProc_Register,0xc0);            GW2VR_AT(WndProc_Deregister,0xc8);
GW2VR_AT(WndProc_SendToGameOnly,0xd0);      GW2VR_AT(InputBinds_Invoke,0xd8);
GW2VR_AT(InputBinds_RegisterWithString,0xe0);GW2VR_AT(InputBinds_RegisterWithStruct,0xe8);
GW2VR_AT(InputBinds_Deregister,0xf0);       GW2VR_AT(GameBinds_PressAsync,0xf8);
GW2VR_AT(GameBinds_ReleaseAsync,0x100);     GW2VR_AT(GameBinds_InvokeAsync,0x108);
GW2VR_AT(GameBinds_Press,0x110);            GW2VR_AT(GameBinds_Release,0x118);
GW2VR_AT(GameBinds_IsBound,0x120);          GW2VR_AT(DataLink_Get,0x128);
GW2VR_AT(DataLink_Share,0x130);
#undef GW2VR_AT
static_assert(sizeof(AddonAPI_t)==0x138+23*8,"host table changed size");
static_assert(offsetof(NexusLinkData_t,Scaling)==8 && offsetof(NexusLinkData_t,IsMoving)==12 &&
              offsetof(NexusLinkData_t,IsGameplay)==14 && offsetof(NexusLinkData_t,Font)==16 &&
              sizeof(NexusLinkData_t)==40,"link data moved");
static_assert(offsetof(AddonDefinition_t,Version)==16 && offsetof(AddonDefinition_t,Load)==40 &&
              offsetof(AddonDefinition_t,Unload)==48 && offsetof(AddonDefinition_t,Flags)==56 &&
              sizeof(AddonDefinition_t)==72,"add-on definition moved");
}
