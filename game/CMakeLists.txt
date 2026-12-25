# The recompiled game: the C++ written by ntr-recomp into NTR_GENERATED_DIR (or the C, with
# --emit-c), plus main.cpp.
file(GLOB NTR_GENERATED_SOURCES CONFIGURE_DEPENDS "${NTR_GENERATED_DIR}/*.cpp" "${NTR_GENERATED_DIR}/*.c")

# The executable and its target take the game's file name (NTR_FILE_STEM, roadmap item 2.1.b):
# the short_name of config/<game>/dumps.json (ie2).
file(READ "${CMAKE_SOURCE_DIR}/config/${NTR_GAME}/dumps.json" NTR_DUMPS_JSON)
string(JSON NTR_FILE_STEM GET "${NTR_DUMPS_JSON}" short_name)
set(NTR_GAME_TARGET "${NTR_FILE_STEM}")

# The generated sources are huge and repetitive: build them at -O1, quietly, to keep compile
# times reasonable.
add_library(game-generated OBJECT ${NTR_GENERATED_SOURCES})
target_link_libraries(game-generated PRIVATE ntr-runtime)
target_include_directories(game-generated PRIVATE "${NTR_GENERATED_DIR}")
target_compile_options(game-generated PRIVATE
    $<$<CXX_COMPILER_ID:GNU,Clang>:-O1 -w -fno-strict-aliasing>
    $<$<CXX_COMPILER_ID:MSVC>:/O1 /w /bigobj>)
set_target_properties(game-generated PROPERTIES C_STANDARD 11 C_STANDARD_REQUIRED ON)
if(MINGW)
    # Too many sections per object for the default COFF format.
    target_compile_options(game-generated PRIVATE -Wa,-mbig-obj)
endif()

option(NTR_TRACE "Record guest function entries (debugging)" OFF)
if(NTR_TRACE)
    target_compile_definitions(game-generated PRIVATE NTR_TRACE)
endif()

if(ANDROID)
    # Android (roadmap 2.7.e, decision 0010, docs/development/ANDROID.md): by default each game is
    # built as a host-loaded dynamic module (libie1.so, libie2.so, ...) loaded exclusively by the
    # single IE Recomp host app via dlopen/dlsym (ntr_module_describe / ntr_module_run). Setting
    # NTR_ANDROID_MODULE=OFF keeps the transitional standalone libmain.so build. Android loads the
    # library at a random address, so savestates relocate pointers into the image (fiber.cpp).
    # Pages of 16 KiB, as Android 15 devices may use.
    option(NTR_ANDROID_MODULE "Build Android target as a host-loaded game module (lib<stem>.so, decision 0010)" ON)
    add_library(${NTR_GAME_TARGET} SHARED main.cpp)
    if(NTR_ANDROID_MODULE)
        set_target_properties(${NTR_GAME_TARGET} PROPERTIES OUTPUT_NAME ${NTR_FILE_STEM})
        target_compile_definitions(${NTR_GAME_TARGET} PRIVATE NTR_ANDROID_MODULE=1)
        target_link_options(${NTR_GAME_TARGET} PRIVATE -Wl,-soname,lib${NTR_FILE_STEM}.so)
    else()
        set_target_properties(${NTR_GAME_TARGET} PROPERTIES OUTPUT_NAME main)
    endif()
    target_link_libraries(${NTR_GAME_TARGET} PRIVATE ntr-runtime game-generated android log)
    target_link_options(${NTR_GAME_TARGET} PRIVATE -Wl,-z,max-page-size=16384)
    # The game's functions call each other directly, not through a table another library could
    # change; their names stay in the file, for Android's crash reports.
    target_link_options(${NTR_GAME_TARGET} PRIVATE -Wl,-Bsymbolic)
    # Without its symbols the library is about 10 times smaller (278 MB -> 27 MB for IE2), which
    # the module bundle on the player's phone takes as is; a debug build keeps them.
    target_link_options(${NTR_GAME_TARGET} PRIVATE $<$<CONFIG:Release,MinSizeRel>:-Wl,--strip-all>)
    return()
endif()

add_executable(${NTR_GAME_TARGET} main.cpp)
target_link_libraries(${NTR_GAME_TARGET} PRIVATE ntr-runtime game-generated)

# A savestate restores the fiber stacks in place, including return addresses into this
# executable (runtime/src/savestate.cpp), so the image must load at the same address on every
# run: no ASLR. The launcher (IE Recomp) links the game the same way. NTR_PIE builds it
# position-independent anyway, as on Android, to test how savestates follow the image there
# (tools/tests/test_ie2_android.py).
option(NTR_PIE "Link the game position-independent (tests of the Android savestates)" OFF)
if(MINGW)
    # GNU ld accepts --large-address-aware only for 32-bit images; 64-bit ones have it already.
    target_link_options(${NTR_GAME_TARGET} PRIVATE -Wl,--disable-dynamicbase $<$<CXX_COMPILER_ID:Clang>:-Wl,--large-address-aware>)
elseif(UNIX AND NOT APPLE AND NOT NTR_PIE)
    target_link_options(${NTR_GAME_TARGET} PRIVATE -no-pie)
endif()

if(WIN32)
    # shell32 for CommandLineToArgvW; icon.rc is the game's icon.
    target_link_libraries(${NTR_GAME_TARGET} PRIVATE shell32)
    target_sources(${NTR_GAME_TARGET} PRIVATE "${CMAKE_BINARY_DIR}/icon.rc")
endif()
