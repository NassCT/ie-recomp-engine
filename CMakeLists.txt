cmake_minimum_required(VERSION 3.28)
project(ie2-recomp LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Savestates bring back stack frames saved by another run, and stack canaries are random per
# run, so the stack protector has to stay off.
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-fno-stack-protector)
endif()

# Single-configuration generators default to an optimised build with debug information.
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# ---------------------------------------------------------------------------------------------
# SDL3 (window, input, timing) for the game. An installed SDL3 is used
# when there is one; a MinGW cross build otherwise downloads the official
# SDL3-devel-<version>-mingw package (SDL3.dll then ships next to the executable). Android takes
# the SDL3 of SDL's Android archive (SDL3-<version>.aar, unpacked as a prefix by
# tools/android.py), named by SDL3_DIR.
# ---------------------------------------------------------------------------------------------
file(READ "${CMAKE_SOURCE_DIR}/VERSION" NTR_ENGINE_VERSION)
string(STRIP "${NTR_ENGINE_VERSION}" NTR_ENGINE_VERSION)

set(NTR_SDL3_VERSION 3.4.18)
set(NTR_SDL3_MINGW_SHA256 049b9dd711e3fb3f8d84feb998dfec54a75e17cf539c4a80ff4d058d839771cf)
find_package(SDL3 CONFIG QUIET)
if(NOT SDL3_FOUND)
    if(MINGW)
        include(FetchContent)
        FetchContent_Declare(sdl3_mingw
            URL https://github.com/libsdl-org/SDL/releases/download/release-${NTR_SDL3_VERSION}/SDL3-devel-${NTR_SDL3_VERSION}-mingw.tar.gz
            URL_HASH SHA256=${NTR_SDL3_MINGW_SHA256}
            DOWNLOAD_EXTRACT_TIMESTAMP ON)
        FetchContent_MakeAvailable(sdl3_mingw)
        find_package(SDL3 CONFIG REQUIRED
            PATHS "${sdl3_mingw_SOURCE_DIR}/x86_64-w64-mingw32"
            NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
    elseif(ANDROID)
        message(FATAL_ERROR "SDL3 for Android not found: use tools/android.py, or -DSDL3_DIR=<prefix>/lib/cmake/SDL3")
    else()
        find_package(SDL3 CONFIG REQUIRED)
    endif()
endif()

# The code generator runs on the build machine: a cross build turns it off and uses a native one.
option(NTR_BUILD_RECOMPILER "Build the ntr-recomp code generator" ON)
if(NTR_BUILD_RECOMPILER)
    add_subdirectory(recompiler)
endif()

add_subdirectory(runtime)

# Single host app's dynamic game module loader (libie_recomp_host.so, decision 0010): no game code.
option(NTR_BUILD_ANDROID_HOST "Build the game-free host dynamic module loader (libie_recomp_host.so)" ON)
if(NTR_BUILD_ANDROID_HOST)
    add_subdirectory(android/host)
endif()

# Windows icon of the game: game/icon_<NTR_GAME>.ico. tools/release.py ships the same file as
# sdk/game/icon.ico.
set(NTR_ICON "${CMAKE_SOURCE_DIR}/game/icon_${NTR_GAME}.ico")
if(NOT EXISTS "${NTR_ICON}")
    message(FATAL_ERROR "game/icon_${NTR_GAME}.ico missing: each game has its own icon")
endif()
file(WRITE "${CMAKE_BINARY_DIR}/icon.rc"
    "// Made by CMakeLists.txt from game/icon.rc's model: the icon of NTR_GAME.\n"
    "1 ICON \"${NTR_ICON}\"\n")

# The comparison of the two 3D renderers (not in the kit, which has no tools/gpu3d_compare).
if(NOT ANDROID AND EXISTS "${CMAKE_SOURCE_DIR}/tools/gpu3d_compare/CMakeLists.txt")
    add_subdirectory(tools/gpu3d_compare)
endif()

# Everything but the game's code in one object file, for a device that compiles only that code.
option(NTR_PREBUILT "Add the ntr-prebuilt target (<stem>-runtime.o, tools/phone.py)" OFF)
if(NTR_PREBUILT)
    add_subdirectory(game/prebuilt)
endif()

# Where ntr-recomp writes the generated C++, or C with --emit-c (tools/analyze.py manifest,
# docs/development/DEVELOPMENT.md). Without generated code there is no game target.
set(NTR_GENERATED_DIR "${CMAKE_SOURCE_DIR}/build/recomp/gen" CACHE PATH "ntr-recomp output directory")
if(NOT EXISTS "${NTR_GENERATED_DIR}/registry.cpp" AND NOT EXISTS "${NTR_GENERATED_DIR}/registry.c")
    message(STATUS "No generated code in ${NTR_GENERATED_DIR}; skipping the game target")
else()
    add_subdirectory(game)
endif()
