#pragma once
// Compiled once against our own table and once against the older header.
#include <cstddef>
#include <vector>
#define AT(m) offsetof(AddonAPI_t,m)
#define HOST_LAYOUT {AT(SwapChain),AT(ImguiContext),AT(ImguiMalloc),AT(ImguiFree),AT(GUI_Register),AT(GUI_Deregister), \
    AT(RequestUpdate),AT(Log),AT(GUI_SendAlert),AT(GUI_RegisterCloseOnEscape),AT(GUI_DeregisterCloseOnEscape), \
    AT(Paths_GetGameDirectory),AT(Paths_GetAddonDirectory),AT(Paths_GetCommonDirectory),AT(MinHook_Create),AT(MinHook_Remove), \
    AT(MinHook_Enable),AT(MinHook_Disable),AT(Events_Raise),AT(Events_Subscribe),AT(Events_Unsubscribe),AT(WndProc_Register), \
    AT(WndProc_Deregister),AT(WndProc_SendToGameOnly),AT(InputBinds_Invoke),AT(InputBinds_RegisterWithString), \
    AT(InputBinds_Deregister),AT(GameBinds_PressAsync),AT(GameBinds_InvokeAsync),AT(GameBinds_IsBound),AT(DataLink_Get), \
    AT(DataLink_Share),sizeof(AddonAPI_t),offsetof(NexusLinkData_t,Scaling),offsetof(NexusLinkData_t,IsMoving), \
    offsetof(NexusLinkData_t,IsGameplay),offsetof(NexusLinkData_t,Font),sizeof(NexusLinkData_t), \
    offsetof(AddonDefinition_t,Version),offsetof(AddonDefinition_t,Load),offsetof(AddonDefinition_t,Unload), \
    offsetof(AddonDefinition_t,Flags),sizeof(AddonDefinition_t),size_t(MH_OK),size_t(MH_ERROR_FUNCTION_NOT_FOUND), \
    size_t(LOGL_WARNING),size_t(LOGL_TRACE),size_t(RT_PreRender),size_t(RT_Render),size_t(RT_PostRender), \
    size_t(RT_OptionsRender),size_t(GB_MapToggle),size_t(GB_CameraReverse),size_t(AF_DisableHotloading)}
std::vector<size_t> olderLayout();
