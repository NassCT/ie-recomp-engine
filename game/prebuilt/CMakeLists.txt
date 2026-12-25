# The whole game program except the game's own code (NTR_PREBUILT, tools/phone.py, decision
# 0015): main.cpp, the runtime and the interface of NTR_GAME, linked once and for all into a
# single object file, <stem>-runtime.o. A phone then compiles only the C written by
# "ntr-recomp --emit-c" and links it with this file: it needs no C++ compiler and none of our
# sources. Whole archives: some of the runtime is only called by that C. It holds no game code: the routine tables (registry.h) are what is left undefined.
file(READ "${CMAKE_SOURCE_DIR}/config/${NTR_GAME}/dumps.json" NTR_DUMPS_JSON)
string(JSON NTR_FILE_STEM GET "${NTR_DUMPS_JSON}" short_name)

add_library(game-entry OBJECT ../main.cpp)
target_link_libraries(game-entry PRIVATE ntr-runtime)

set(NTR_PREBUILT_OBJECT "${CMAKE_CURRENT_BINARY_DIR}/${NTR_FILE_STEM}-runtime.o")

# Android: a library for the app, not a program. The C++ library and the compiler's own helpers go
# in too, since the phone has neither; the system's libraries stay outside (tools/phone.py).
set(NTR_PREBUILT_SYSTEM "")
set(NTR_PREBUILT_STRIP "")
if(ANDROID)
    enable_language(C)
    target_sources(game-entry PRIVATE android_library.c)
    target_compile_definitions(game-entry PRIVATE NTR_ANDROID_MODULE=1)
    execute_process(COMMAND ${CMAKE_CXX_COMPILER} --target=${CMAKE_CXX_COMPILER_TARGET} -print-libgcc-file-name
                    OUTPUT_VARIABLE NTR_BUILTINS OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
    set(NTR_PREBUILT_SYSTEM -lc++_static -lc++abi "${NTR_BUILTINS}" -l:libunwind.a)
    # The NDK compiles with debug data, ten times the size of the rest; LLD keeps it with -r.
    set(NTR_PREBUILT_STRIP COMMAND ${CMAKE_STRIP} --strip-debug "${NTR_PREBUILT_OBJECT}")
endif()

set(NTR_PREBUILT_TARGET "")
if(CMAKE_CXX_COMPILER_TARGET)
    set(NTR_PREBUILT_TARGET "--target=${CMAKE_CXX_COMPILER_TARGET}")
endif()
add_custom_command(OUTPUT "${NTR_PREBUILT_OBJECT}"
    COMMAND ${CMAKE_CXX_COMPILER} ${NTR_PREBUILT_TARGET} -fuse-ld=lld -r -nostdlib -o "${NTR_PREBUILT_OBJECT}"
            $<TARGET_OBJECTS:game-entry>
            -Wl,--whole-archive $<TARGET_FILE:ntr-runtime> $<TARGET_FILE:ntr-ui> $<TARGET_FILE:ntr-common> -Wl,--no-whole-archive
            ${NTR_PREBUILT_SYSTEM}
            -Wl,--strip-debug
    ${NTR_PREBUILT_STRIP}
    DEPENDS game-entry $<TARGET_OBJECTS:game-entry> ntr-runtime ntr-ui ntr-common
    COMMAND_EXPAND_LISTS VERBATIM)
add_custom_target(ntr-prebuilt DEPENDS "${NTR_PREBUILT_OBJECT}")
