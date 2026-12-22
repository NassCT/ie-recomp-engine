# Example native mods (docs/mods/NATIVE-MODS.md). Each one is a plain C shared library built
# against runtime/include/ntr/ie_mod_api.h only: it never links against the game.
#
#   cmake -S examples/native-mods -B build/native-mods && cmake --build build/native-mods
#
# gives build/native-mods/mods/<mod>/ (mod.ini, mod.json, settings.json, native/<library>):
# copy those folders into the game's mods/ folder and enable them in the launcher.
cmake_minimum_required(VERSION 3.20)
project(ie_native_mods C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_VISIBILITY_PRESET hidden)
set(IE_MOD_API_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../runtime/include/ntr")

function(ie_native_mod folder library)
    set(out "${CMAKE_BINARY_DIR}/mods/${folder}")
    add_library(${library} MODULE ${ARGN})
    target_include_directories(${library} PRIVATE "${IE_MOD_API_DIR}")
    # The same file name on every platform: <library>.dll, .so or .dylib (mod.json's "library").
    # "$<1:...>": multi-config generators (Visual Studio) would otherwise add a Debug/ or Release/
    # folder under native/.
    set_target_properties(${library} PROPERTIES PREFIX "" LIBRARY_OUTPUT_DIRECTORY "$<1:${out}/native>"
                          RUNTIME_OUTPUT_DIRECTORY "$<1:${out}/native>")
    if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(${library} PRIVATE -Wall -Wextra -Werror)
    endif()
    if(MINGW)
        target_link_options(${library} PRIVATE -static-libgcc)
    endif()
    if(UNIX)
        target_link_libraries(${library} PRIVATE m)
    endif()
    foreach(file mod.ini mod.json settings.json)
        configure_file("${CMAKE_CURRENT_SOURCE_DIR}/${folder}/${file}" "${out}/${file}" COPYONLY)
    endforeach()
endfunction()

ie_native_mod(sans-tactile sans_tactile sans-tactile/src/sans_tactile.c)
ie_native_mod(marche-rapide marche_rapide marche-rapide/src/marche_rapide.c)
ie_native_mod(debug-overlay debug_overlay debug-overlay/src/debug_overlay.c)
ie_native_mod(texte-instantane texte_instantane texte-instantane/src/texte_instantane.c)
ie_native_mod(sans-tactile-matchs sans_tactile_matchs sans-tactile-matchs/src/sans_tactile_matchs.c)
ie_native_mod(gains-x2 gains_x2 gains-x2/src/gains_x2.c)
