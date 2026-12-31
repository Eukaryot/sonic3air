cmake_minimum_required(VERSION 3.16)

if (NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if (NOT DEFINED ENV{VITASDK})
    message(FATAL_ERROR "Please define VITASDK env var to point to your SDK path or set CMAKE_TOOLCHAIN_FILE.")
  endif()
  set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "Toolchain file")
endif()

if (NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

project(sonic3air C CXX)
include("${VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "Sonic 3 A.I.R.")
set(VITA_TITLEID "SAIR30000")
set(VITA_VPKNAME "sonic3air")
set(VITA_VERSION "01.21")
set(VITA_MKSFOEX_FLAGS "-d ATTRIBUTE2=12")

# ON reproduces the flags of the original port, to compare performance on hardware
option(VITA_LEGACY_FLAGS "Use the original port's -O1 / no-inlining flags" OFF)

set(ROOT ${CMAKE_SOURCE_DIR}/../../../..)
set(EXT ${ROOT}/framework/external)
set(SCE_SYS ${CMAKE_SOURCE_DIR}/../../___internal/sce_sys)

set(COMMON_FLAGS "-DARM -D__arm__ -mcpu=cortex-a9 -mfpu=neon -mfloat-abi=hard -fsigned-char -g1")
if (VITA_LEGACY_FLAGS)
  set(OPT_FLAGS "-O1 -fno-inline-functions -fno-inline-functions-called-once -fno-optimize-sibling-calls")
  set(OPT_CXX_FLAGS "-fno-default-inline")
else()
  set(OPT_FLAGS "-O2 -ftree-vectorize -fno-math-errno -ffunction-sections -fdata-sections")
endif()
# Don't include local paths (and thus possibly user names) in the executable
get_filename_component(ROOT_ABSOLUTE ${ROOT} ABSOLUTE)
set(COMMON_FLAGS "${COMMON_FLAGS} -ffile-prefix-map=${ROOT_ABSOLUTE}=. -ffile-prefix-map=${CMAKE_SOURCE_DIR}/../../../..=.")
set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} ${COMMON_FLAGS}")
set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} ${COMMON_FLAGS} -std=gnu++20 -Wno-psabi")
set(CMAKE_C_FLAGS_RELEASE "${OPT_FLAGS}")
set(CMAKE_CXX_FLAGS_RELEASE "${OPT_FLAGS} ${OPT_CXX_FLAGS}")

include_directories(
  ${EXT}/ogg-vorbis/libogg/include
  ${EXT}/ogg-vorbis/libvorbis/include
  ${EXT}/zlib/zlib
  ${EXT}/zlib/zlib/contrib/minizip
  ${ROOT}/librmx/source
  ${ROOT}/Oxygen/lemonscript/source
  ${ROOT}/Oxygen/oxygenengine/source
  ${ROOT}/Oxygen/sonic3air/source
  ${VITASDK}/arm-vita-eabi/include/SDL2)

# Bundled third-party libraries
file(GLOB OGGVORBIS_SOURCES ${EXT}/ogg-vorbis/libogg/src/*.c ${EXT}/ogg-vorbis/libvorbis/lib/*.c)
list(FILTER OGGVORBIS_SOURCES EXCLUDE REGEX "/(psytune|tone|barkmel|test_.*|test)\\.c$")
add_library(oggvorbis STATIC ${OGGVORBIS_SOURCES})
target_include_directories(oggvorbis PRIVATE ${EXT}/ogg-vorbis/libvorbis/lib)

file(GLOB ZLIB_SOURCES ${EXT}/zlib/zlib/*.c)
set(MZ ${EXT}/zlib/zlib/contrib/minizip)
add_library(zmini STATIC ${ZLIB_SOURCES} ${MZ}/ioapi.c ${MZ}/unzip.c ${MZ}/zip.c)
target_compile_definitions(zmini PRIVATE USE_FILE32API HAVE_UNISTD_H)
target_compile_options(zmini PRIVATE -Wno-implicit-function-declaration -Wno-int-conversion -w)

# Engine and game: sources are globbed, so upstream changes don't need a list update
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS
  ${ROOT}/librmx/source/rmxbase/*.cpp
  ${ROOT}/librmx/source/rmxmedia/*.cpp
  ${ROOT}/librmx/source/rmxext_oggvorbis/*.cpp
  ${ROOT}/Oxygen/lemonscript/source/lemon/*.cpp
  ${ROOT}/Oxygen/oxygenengine/source/oxygen_netcore/*.cpp
  ${ROOT}/Oxygen/oxygenengine/source/oxygen/*.cpp
  ${ROOT}/Oxygen/sonic3air/source/sonic3air/*.cpp)

add_executable(${CMAKE_PROJECT_NAME} ${GAME_SOURCES}
  ${ROOT}/Oxygen/sonic3air/source/sonic3air/platform/vita/trophies.c)

# The stack size is only read by vita-elf-create, so without "-u" the linker would remove it, leaving just the default of 256 KB
target_link_options(${CMAKE_PROJECT_NAME} PRIVATE -Wl,--gc-sections -Wl,-u,sceUserMainThreadStackSize -Wl,-u,vitaSegmentPadding)
target_link_libraries(${CMAKE_PROJECT_NAME}
  oggvorbis zmini SceNpTrophy_stub
  SDL2 vitaGL vitashark mathneon SceShaccCgExt
  SceDisplay_stub SceGxm_stub SceNet_stub SceNetCtl_stub SceAppUtil_stub
  SceSysmodule_stub SceCtrl_stub SceHid_stub SceTouch_stub SceAudio_stub
  SceAudioIn_stub SceCamera_stub SceIme_stub
  taihen_stub SceKernelDmacMgr_stub ScePower_stub SceRtc_stub SceCommonDialog_stub
  ScePgf_stub SceMotion_stub SceFiber_stub SceAppMgr_stub SceShaccCg_stub stdc++
  -Wl,--whole-archive pthread -Wl,--no-whole-archive m c)

vita_create_self(eboot.bin ${CMAKE_PROJECT_NAME} UNSAFE NOASLR)
# Precompiled shaders for the sceGXM renderer, see update-shaders.sh
file(GLOB GXP_FILES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/gxp/*.gxp)
set(GXP_ARGS)
foreach (GXP_FILE ${GXP_FILES})
  get_filename_component(GXP_NAME ${GXP_FILE} NAME)
  list(APPEND GXP_ARGS FILE ${GXP_FILE} shaders/${GXP_NAME})
endforeach()

vita_create_vpk(${VITA_VPKNAME}.vpk ${VITA_TITLEID} eboot.bin
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILE ${SCE_SYS}/icon0.png sce_sys/icon0.png
  FILE ${SCE_SYS}/pic0.png sce_sys/pic0.png
  FILE ${SCE_SYS}/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE ${SCE_SYS}/livearea/contents/bg0.png sce_sys/livearea/contents/bg0.png
  FILE ${SCE_SYS}/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  FILE ${SCE_SYS}/trophy/SAIR30000_00/TROPHY.TRP sce_sys/trophy/SAIR30000_00/TROPHY.TRP
  ${GXP_ARGS})
