cmake_minimum_required(VERSION 3.24)
# Writes the resource script and the hash table of one setup program.
# ITEMS lists "<path in the game folder>|<file>". An empty path is the loader.
include("${CMAKE_CURRENT_LIST_DIR}/../src/host/GoodRenderRelease.cmake")
set(have_render FALSE)
file(STRINGS "${ITEMS}" rows ENCODING UTF-8)
string(REPLACE "." "," numbers "${VERSION}")
set(table "")
set(resources "")
set(kind "nonproduction")
if("${STANDIN}" STREQUAL "0" AND "${BUILD_CONFIG}" STREQUAL "Release")
    set(kind "production")
endif()
set(id 101)
foreach(row IN LISTS rows)
    string(REGEX MATCH "^([^|]*)\\|(.+)$" ok "${row}")
    if(NOT ok)
        message(FATAL_ERROR "Bad payload row: ${row}")
    endif()
    set(target "${CMAKE_MATCH_1}")
    set(file "${CMAKE_MATCH_2}")
    file(SHA256 "${file}" sha)
    if("${STANDIN}" STREQUAL "0" AND "${target}" STREQUAL "addons/GW2VR/runtime/GoodRender.dll")
        if(have_render OR NOT sha STREQUAL GW2VR_GOOD_RENDER_SHA256)
            message(FATAL_ERROR "Expected exactly one approved Good Render DLL. Check GW2VR_GOOD_RENDER.")
        endif()
        set(have_render TRUE)
    endif()
    file(SIZE "${file}" size)
    string(REPLACE "/" "\\\\" target "${target}")
    string(APPEND table "    {${id},L\"${target}\",\"${sha}\",${size}u},\n")
    string(APPEND resources "${id} RCDATA \"${file}\"\n")
    math(EXPR id "${id}+1")
endforeach()
if("${STANDIN}" STREQUAL "0" AND NOT have_render)
    message(FATAL_ERROR "Missing Good Render in the player installer")
endif()
file(WRITE "${OUT}/PayloadTable.h" "#pragma once
#define GW2VR_SETUP_VERSION L\"${VERSION}\"
#define GW2VR_SETUP_STANDIN ${STANDIN}
struct PayloadRow { unsigned short id; const wchar_t* path; const char* sha; unsigned size; };
static constexpr PayloadRow payloadTable[]={
${table}};
")
file(WRITE "${OUT}/Payload.rc" "#include <winver.h>
1 ICON \"${ICON}\"
1 24 \"${MANIFEST}\"
${resources}1 VERSIONINFO
FILEVERSION ${numbers}
PRODUCTVERSION ${numbers}
FILEOS VOS_NT_WINDOWS32
FILETYPE VFT_APP
BEGIN
 BLOCK \"StringFileInfo\" BEGIN BLOCK \"040904b0\" BEGIN
  VALUE \"ProductName\",\"GW2VR\"
  VALUE \"FileDescription\",\"GW2VR Setup\"
  VALUE \"CompanyName\",\"GW2VR\"
  VALUE \"OriginalFilename\",\"GW2VR-Setup.exe\"
  VALUE \"GW2VRSetupKind\",\"${kind}\"
  VALUE \"FileVersion\",\"${VERSION}\"
  VALUE \"ProductVersion\",\"${VERSION}\"
 END END
 BLOCK \"VarFileInfo\" BEGIN VALUE \"Translation\",0x409,1200 END
END
")
