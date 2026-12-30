# GW2VR-Setup.exe. Add this folder after the targets GW2VRProxy and GW2VRCore.
# Everything here uses the static C++ runtime, whatever the rest of the tree uses.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
set(GW2VR_GOOD_RENDER "${PROJECT_SOURCE_DIR}/third_party/good_render/bin/GoodRender.dll" CACHE FILEPATH
    "Good Render release file that goes into the setup program")

# A stand-in DLL without any C++ runtime, a few kilobytes each.
function(gw2vr_stub name product description company version)
    set(STUB_PRODUCT "${product}")
    set(STUB_DESCRIPTION "${description}")
    set(STUB_COMPANY "${company}")
    set(STUB_VERSION "${version}")
    string(REPLACE "." "," STUB_NUMBERS "${version}")
    configure_file(Stub.rc.in "${CMAKE_CURRENT_BINARY_DIR}/stubs/${name}.rc" @ONLY)
    add_library(${name} SHARED Stub.cpp "${CMAKE_CURRENT_BINARY_DIR}/stubs/${name}.rc")
    target_compile_definitions(${name} PRIVATE ${ARGN})
    target_compile_options(${name} PRIVATE /GS-)
    target_link_options(${name} PRIVATE /NODEFAULTLIB /ENTRY:DllMain /Brepro)
    set_target_properties(${name} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/stubs/$<CONFIG>")
endfunction()

add_library(setup_core STATIC Core.cpp Find.cpp Probe.cpp Apply.cpp Ui.cpp Flow.cpp)
target_include_directories(setup_core PUBLIC .)
target_link_libraries(setup_core PUBLIC comctl32 bcrypt shell32 ole32 advapi32 version user32)
target_compile_options(setup_core PRIVATE /W4)

set(licences "${CMAKE_CURRENT_BINARY_DIR}/LICENSES.txt")
file(GLOB licence_files CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/LICENSE*" "${PROJECT_SOURCE_DIR}/third_party/*/LICENSE*"
    "${PROJECT_SOURCE_DIR}/third_party/*/LICENCE*" "${PROJECT_SOURCE_DIR}/third_party/*/COPYING*")
add_custom_command(OUTPUT "${licences}"
    COMMAND ${CMAKE_COMMAND} "-DSOURCE=${PROJECT_SOURCE_DIR}" "-DOUT=${licences}" -P "${CMAKE_CURRENT_SOURCE_DIR}/Licences.cmake"
    DEPENDS Licences.cmake ${licence_files} VERBATIM)
add_custom_target(SetupLicences DEPENDS "${licences}")

# gw2vr_setup(<target> <version> <stand-in 0|1> <main defines> ITEMS "<path>|<file>"... DEPENDS <targets>...)
function(gw2vr_setup name version standin defines)
    cmake_parse_arguments(arg "" "" "ITEMS;DEPENDS" ${ARGN})
    set(dir "${CMAKE_CURRENT_BINARY_DIR}/${name}/$<CONFIG>")
    set(files "")
    foreach(item IN LISTS arg_ITEMS)
        string(REGEX REPLACE "^[^|]*\\|" "" file "${item}")
        list(APPEND files "${file}")
    endforeach()
    string(REPLACE ";" "\n" rows "${arg_ITEMS}")
    file(GENERATE OUTPUT "${dir}/items.txt" CONTENT "${rows}\n")
    add_custom_command(OUTPUT "${dir}/PayloadTable.h" "${dir}/Payload.rc"
        COMMAND ${CMAKE_COMMAND} "-DITEMS=${dir}/items.txt" "-DOUT=${dir}" "-DVERSION=${version}" "-DSTANDIN=${standin}"
            "-DBUILD_CONFIG=$<CONFIG>"
            "-DICON=${CMAKE_CURRENT_SOURCE_DIR}/setup.ico" "-DMANIFEST=${CMAKE_CURRENT_SOURCE_DIR}/setup.manifest"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/Embed.cmake"
        DEPENDS Embed.cmake "${PROJECT_SOURCE_DIR}/src/host/GoodRenderRelease.cmake"
            setup.ico setup.manifest "${dir}/items.txt" ${files} ${arg_DEPENDS} VERBATIM)
    add_executable(${name} WIN32 Main.cpp Payloads.cpp "${dir}/PayloadTable.h" "${dir}/Payload.rc")
    add_dependencies(${name} SetupLicences)
    target_include_directories(${name} PRIVATE "${dir}")
    target_compile_definitions(${name} PRIVATE ${defines})
    target_compile_options(${name} PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/W4>)
    target_link_libraries(${name} PRIVATE setup_core)
    # Look for system DLLs in System32 only, not beside a downloaded file.
    target_link_options(${name} PRIVATE /MANIFEST:NO /DEPENDENTLOADFLAG:0x800)
endfunction()

if(NOT TARGET GW2VRProxy OR NOT TARGET GW2VRCore)
    message(FATAL_ERROR "The player installer requires both GW2VRProxy and GW2VRCore")
endif()
set(setup_target GW2VR-Setup)
set(standin 0)
set(render "${GW2VR_GOOD_RENDER}")
set(render_target "")
if(NOT EXISTS "${render}" OR IS_DIRECTORY "${render}")
    if(NOT BUILD_TESTING)
        message(FATAL_ERROR "GW2VR-Setup requires GW2VR_GOOD_RENDER to point to GoodRender.dll")
    endif()
    set(setup_target GW2VR-Setup-Fixture)
    message(WARNING "Good Render is missing. Only the non-installable GW2VR-Setup-Fixture target is available.")
    gw2vr_stub(SetupStubRender "Good Render" "Stand-in" "GW2VR" 1.0.0.0 "STUB_ADDON=nullptr")
    set(render "$<TARGET_FILE:SetupStubRender>")
    set(render_target SetupStubRender)
    set(standin 1)
endif()
gw2vr_setup(${setup_target} ${PROJECT_VERSION} ${standin} ""
    ITEMS "|$<TARGET_FILE:GW2VRProxy>" "addons/GW2VR/GW2VR.dll|$<TARGET_FILE:GW2VRCore>"
        "addons/GW2VR/runtime/GoodRender.dll|${render}" "addons/GW2VR/LICENSES.txt|${licences}"
    DEPENDS GW2VRProxy GW2VRCore ${render_target})
if(NOT standin)
    add_custom_command(TARGET GW2VR-Setup POST_BUILD COMMAND ${CMAKE_COMMAND} "-DFILE=$<TARGET_FILE:GW2VR-Setup>"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/Checksum.cmake" VERBATIM)
endif()

if(BUILD_TESTING)
    add_test(NAME Installer-render-pin COMMAND ${CMAKE_COMMAND}
        "-DOUT=${CMAKE_CURRENT_BINARY_DIR}/render-pin-test" "-DRENDER=${GW2VR_GOOD_RENDER}"
        -P "${PROJECT_SOURCE_DIR}/tests/EmbedTests.cmake")
    set_tests_properties(Installer-render-pin PROPERTIES LABELS "installer;offline-vr" TIMEOUT 30)
    # Lookalikes with the version texts seen on real files. They hold no foreign code.
    gw2vr_stub(FakeNexus "Nexus" "Nexus" "Raidcore" 2026.12.8.1165)
    gw2vr_stub(FakeArc "" "arcdps" "" 1.0.0.0 "STUB_ADDON=nullptr")
    gw2vr_stub(FakeReShade "ReShade" "ReShade" "crosire" 6.0.0.0)
    gw2vr_stub(FakeOld "" "" "" 0.0.0.0 "STUB_ADDON=\"GW2 VR Material Lab\"")
    gw2vr_stub(TestProxyA "GW2VR" "GW2VR loader" "GW2VR" 1.0.0.0 STUB_HOST)
    gw2vr_stub(TestProxyB "GW2VR" "GW2VR loader" "GW2VR" 1.1.0.0 STUB_HOST)
    gw2vr_stub(TestCoreA "GW2VR" "GW2VR" "GW2VR" 1.0.0.0 STUB_CORE)
    gw2vr_stub(TestCoreB "GW2VR" "GW2VR" "GW2VR" 1.1.0.0 STUB_CORE)
    gw2vr_stub(TestRender "Good Render" "Stand-in" "GW2VR" 1.0.0.0 "STUB_ADDON=nullptr")
    set(shared "addons/GW2VR/runtime/GoodRender.dll|$<TARGET_FILE:TestRender>" "addons/GW2VR/LICENSES.txt|${licences}")
    # Version A has one file more than B, so an update has something to remove.
    gw2vr_setup(SetupTestA 1.0.0.0 1 GW2VR_SETUP_TEST=1
        ITEMS "|$<TARGET_FILE:TestProxyA>" "addons/GW2VR/GW2VR.dll|$<TARGET_FILE:TestCoreA>" ${shared}
            "addons/GW2VR/runtime/Extra.txt|${CMAKE_CURRENT_SOURCE_DIR}/setup.manifest"
        DEPENDS TestProxyA TestCoreA TestRender)
    gw2vr_setup(SetupTestB 1.1.0.0 1 GW2VR_SETUP_TEST=1
        ITEMS "|$<TARGET_FILE:TestProxyB>" "addons/GW2VR/GW2VR.dll|$<TARGET_FILE:TestCoreB>" ${shared}
        DEPENDS TestProxyB TestCoreB TestRender)
    # Stands in for Gw2-64.exe, including the handoff to SetupTestB.
    add_executable(FakeGame EXCLUDE_FROM_ALL ../tests/FakeGame.cpp)
    target_compile_options(FakeGame PRIVATE /W4)

    foreach(t InstallerTests InstallerE2E)
        add_executable(${t} ../tests/${t}.cpp setup.manifest)
        target_link_libraries(${t} PRIVATE setup_core)
        target_compile_options(${t} PRIVATE /W4)
        target_link_options(${t} PRIVATE /DEPENDENTLOADFLAG:0x800)
        add_dependencies(${t} FakeGame FakeNexus FakeArc FakeReShade FakeOld)
        target_compile_definitions(${t} PRIVATE "STUBS=L\"${CMAKE_CURRENT_BINARY_DIR}/stubs/$<CONFIG>/\"")
    endforeach()
    target_link_libraries(InstallerTests PRIVATE gdi32)
    add_dependencies(InstallerTests TestProxyA TestProxyB TestCoreA TestCoreB)
    add_dependencies(InstallerE2E SetupTestA SetupTestB ${setup_target})
    foreach(part plan faults files dialogs)
        add_test(NAME Installer-${part} COMMAND InstallerTests ${part} "${CMAKE_CURRENT_BINARY_DIR}/games/${part}" "$<TARGET_FILE:FakeGame>")
        list(APPEND installer_tests Installer-${part})
    endforeach()
    foreach(part rounds crash guard waitpid windows shipped)
        add_test(NAME InstallerE2E-${part} COMMAND InstallerE2E ${part} "${CMAKE_CURRENT_BINARY_DIR}/games/e2e-${part}"
            "$<TARGET_FILE:FakeGame>" "$<TARGET_FILE:SetupTestA>" "$<TARGET_FILE:SetupTestB>" "$<TARGET_FILE:${setup_target}>")
        list(APPEND installer_tests InstallerE2E-${part})
    endforeach()
    set_tests_properties(${installer_tests} PROPERTIES LABELS "installer" TIMEOUT 120)
    if(TARGET GW2VRLab)
        add_test(NAME Installer-oldaddon COMMAND InstallerTests oldaddon "$<TARGET_FILE:GW2VRLab>")
        set_tests_properties(Installer-oldaddon PROPERTIES LABELS "installer" TIMEOUT 30)
    endif()
endif()
