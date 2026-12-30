# Minimal PC (Linux) build of the game, used to create scripts.bin, the data packages
# and nativized script code for the Vita. Uses bundled headers and system runtime libraries.
cmake_minimum_required(VERSION 3.16)
project(s3air_hosttool C CXX)
if (NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_C_FLAGS_RELEASE "-O1")
set(CMAKE_CXX_FLAGS_RELEASE "-O1")
add_compile_options(-w)
add_definitions(-DGLEW_NO_GLU -DGLEW_STATIC)

set(ROOT ${CMAKE_SOURCE_DIR}/../../../../..)
set(EXT ${ROOT}/framework/external)
set(LIBDIR /usr/lib/x86_64-linux-gnu CACHE PATH "System library directory")

# The engine includes <SDL2/SDL.h> on Linux
file(MAKE_DIRECTORY ${CMAKE_BINARY_DIR}/shim)
file(CREATE_LINK ${EXT}/sdl/SDL2/include ${CMAKE_BINARY_DIR}/shim/SDL2 SYMBOLIC)

include_directories(
  ${CMAKE_BINARY_DIR}/shim ${EXT}/sdl/SDL2/include ${EXT}/curl/curl/include
  ${EXT}/ogg-vorbis/libogg/include ${EXT}/ogg-vorbis/libvorbis/include
  ${EXT}/zlib/zlib ${EXT}/zlib/zlib/contrib/minizip
  ${ROOT}/librmx/source ${ROOT}/librmx/source/rmxmedia/_glew
  ${ROOT}/Oxygen/lemonscript/source ${ROOT}/Oxygen/oxygenengine/source
  ${ROOT}/Oxygen/sonic3air/source ${ROOT}/Oxygen/sonic3air/source/external)

file(GLOB OGGVORBIS_SOURCES ${EXT}/ogg-vorbis/libogg/src/*.c ${EXT}/ogg-vorbis/libvorbis/lib/*.c)
list(FILTER OGGVORBIS_SOURCES EXCLUDE REGEX "/(psytune|tone|barkmel|test_.*|test)\\.c$")
add_library(oggvorbis STATIC ${OGGVORBIS_SOURCES})
target_include_directories(oggvorbis PRIVATE ${EXT}/ogg-vorbis/libvorbis/lib)

file(GLOB ZLIB_SOURCES ${EXT}/zlib/zlib/*.c)
set(MZ ${EXT}/zlib/zlib/contrib/minizip)
add_library(zmini STATIC ${ZLIB_SOURCES} ${MZ}/ioapi.c ${MZ}/unzip.c ${MZ}/zip.c)
target_compile_definitions(zmini PRIVATE HAVE_UNISTD_H)

file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS
  ${ROOT}/librmx/source/rmxbase/*.cpp
  ${ROOT}/librmx/source/rmxmedia/*.cpp
  ${ROOT}/librmx/source/rmxmedia/_glew/glew.c
  ${ROOT}/librmx/source/rmxext_oggvorbis/*.cpp
  ${ROOT}/Oxygen/lemonscript/source/lemon/*.cpp
  ${ROOT}/Oxygen/oxygenengine/source/oxygen_netcore/*.cpp
  ${ROOT}/Oxygen/oxygenengine/source/oxygen/*.cpp
  ${ROOT}/Oxygen/sonic3air/source/sonic3air/*.cpp)

find_package(Threads REQUIRED)
add_executable(s3air_host ${GAME_SOURCES})
target_link_libraries(s3air_host oggvorbis zmini Threads::Threads
  ${LIBDIR}/libSDL2-2.0.so.0 ${LIBDIR}/libcurl.so.4 ${LIBDIR}/libGL.so.1 dl stdc++fs)
