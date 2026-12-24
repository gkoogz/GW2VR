# Third-party notices

- [Nexus](https://github.com/RaidcoreGG/Nexus-Template-cpp) API v6 declaration header by K. Bieniek, supplied with TexRip. The header carries the Raidcore.GG MIT notice. See [license](third_party/nexus/LICENSE). Only the tests and the oldest targets still read it. The product declares the same table itself in `src/host/Abi.h`. The Nexus host is separate and not needed.
- [Dear ImGui 1.80](https://github.com/ocornut/imgui/tree/v1.80) by Omar Cornut and contributors, supplied with TexRip. See [license](third_party/imgui/LICENSE.txt). The Win32 and Direct3D 11 backends in `third_party/imgui/backends` are the unchanged files of the same release.
- [GW2 Good Render header](https://github.com/HasKha/gw2-good-render/blob/a39549a6342fb64c1df4b222c924316218c446d6/include/good_render.h) by Haskha, Moment version 4. See [license](third_party/good_render/LICENSE).
- [Khronos OpenXR SDK loader](https://github.com/KhronosGroup/OpenXR-SDK/tree/release-1.1.65) from The Khronos Group Inc., statically linked. See [Apache 2.0](third_party/openxr/LICENSE) and the included [JsonCpp license](third_party/openxr/LICENSE.jsoncpp).
- [GW2 Good Render 1.14.1](https://github.com/HasKha/gw2-good-render/releases/tag/v1.14.1) by Haskha, the unchanged release binary in `third_party/good_render/bin/GoodRender.dll`. MIT, see [license](third_party/good_render/LICENSE). GW2VR refuses to load a file with another hash.
- [MinHook 1.3.4](https://github.com/TsudaKageyu/minhook/tree/v1.3.4) by Tsuda Kageyu, with Hacker Disassembler Engine 64 by Vyacheslav Patkov, statically linked. See [BSD 2-Clause license](third_party/minhook/LICENSE.txt).

| File | SHA-256 |
| --- | --- |
| `GoodRender.dll` | `57a692230480ddcef854c6d232764f18018e23e5c359b1c6771d71a5b0ca78e5` |
| `minhook-1.3.4.zip`, source archive of the tag | `172708123daa0c98d20d3a980b16a50be14af243dc95dee6f79c24193ad010e4` |
| `imgui_impl_dx11.cpp` | `67ea6e48fa44d827ef50157d3cf36760ffe260c6642eaf9a04f6586016e13c33` |
| `imgui_impl_dx11.h` | `061818c5afa068c6ac7682bd171ba6a39001106c57aece8a862975b39ee81ea6` |
| `imgui_impl_win32.cpp` | `75172b9d5f371d3c3cecd7a8a288d1f4753a5bf3800477874733be0a4e94225d` |
| `imgui_impl_win32.h` | `f746116c96e30bdb314554b7128387a7d711533c8f636d5ac540946616022914` |

GW2VR is an independent, AI-assisted prototype. Its first entry points and menu setup were adapted from the author’s [TexRip project](https://github.com/gkoogz/TexRip). No game assets, client executable or Nexus host are included. The licenses above apply to their respective components.
