# The recompiled game: the C++ written by ntr-recomp into NTR_GENERATED_DIR, plus main.cpp.
file(GLOB NTR_GENERATED_SOURCES CONFIGURE_DEPENDS "${NTR_GENERATED_DIR}/*.cpp")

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
if(MINGW)
    # Too many sections per object for the default COFF format.
    target_compile_options(game-generated PRIVATE -Wa,-mbig-obj)
endif()

option(NTR_TRACE "Record guest function entries (debugging)" OFF)
if(NTR_TRACE)
    target_compile_definitions(game-generated PRIVATE NTR_TRACE)
endif()

add_executable(${NTR_GAME_TARGET} main.cpp)
target_link_libraries(${NTR_GAME_TARGET} PRIVATE ntr-runtime game-generated)

# A savestate restores the fiber stacks in place, including return addresses into this
# executable (runtime/src/savestate.cpp), so the image must load at the same address on every
# run: no ASLR. The launcher (IE Recomp) links the game the same way.
if(MINGW)
    # GNU ld accepts --large-address-aware only for 32-bit images; 64-bit ones have it already.
    target_link_options(${NTR_GAME_TARGET} PRIVATE -Wl,--disable-dynamicbase $<$<CXX_COMPILER_ID:Clang>:-Wl,--large-address-aware>)
elseif(UNIX AND NOT APPLE)
    target_link_options(${NTR_GAME_TARGET} PRIVATE -no-pie)
endif()

if(WIN32)
    # shell32 for CommandLineToArgvW; icon.rc is the game's icon.
    target_link_libraries(${NTR_GAME_TARGET} PRIVATE shell32)
    target_sources(${NTR_GAME_TARGET} PRIVATE "${CMAKE_BINARY_DIR}/icon.rc")
endif()
