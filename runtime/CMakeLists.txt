# Files, settings, hashes, dumps and the game data package.
add_library(ntr-common STATIC
    game/layout.cpp
    game/save_file.cpp
    game/save_vault.cpp
    game/state.cpp
    src/achievements.cpp
    src/bundle.cpp
    src/config.cpp
    src/files.cpp
    src/hash.cpp
    src/json.cpp
    src/lang.cpp
    src/mod_settings.cpp
    src/module_loader.cpp
    src/nitro.cpp
    src/package.cpp
    src/recomp_achievements.cpp
    src/savedata.cpp
    src/setup.cpp
    src/speedrun.cpp
)
set_target_properties(ntr-common PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(ntr-common PUBLIC include)
target_compile_options(ntr-common PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra>)
if(CMAKE_DL_LIBS)
    target_link_libraries(ntr-common PUBLIC ${CMAKE_DL_LIBS})
endif()

# Which game's dumps this build accepts (config/<game>, header from tools/gen_known_dumps.py).
# Inazuma Eleven 2 (ie2fr) is the only game for now; another one brings its own config/<game>,
# known_dumps_<game>.h and game_<game>.h.
set(NTR_GAME "ie2fr" CACHE STRING "Game config: config/<game> and runtime/src/known_dumps_<game>.h")
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/known_dumps_${NTR_GAME}.h")
    message(FATAL_ERROR "runtime/src/known_dumps_${NTR_GAME}.h missing: run python tools/gen_known_dumps.py --game ${NTR_GAME}")
endif()
# The engine's data addresses (game.h), written by hand per game.
if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/game_${NTR_GAME}.h")
    message(FATAL_ERROR "runtime/src/game_${NTR_GAME}.h missing (see runtime/src/game.h)")
endif()
target_compile_definitions(ntr-common PUBLIC "NTR_KNOWN_DUMPS_HEADER=\"known_dumps_${NTR_GAME}.h\""
                                             "NTR_GAME_HEADER=\"game_${NTR_GAME}.h\""
                                             "NTR_GAME_ID=\"${NTR_GAME}\""
                                             "NTR_ENGINE_VERSION=\"${NTR_ENGINE_VERSION}\""
                                             "NTR_SDL3_VERSION=\"${NTR_SDL3_VERSION}\"")

# Dear ImGui (pinned release) and the screens of the game's pause menu.
include(FetchContent)
FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/refs/tags/v1.92.9b.tar.gz
    URL_HASH SHA256=21d8a0a565e85dce943e375db00812c2f3f0ab21f3f0f7964e364a63422d7f99
    DOWNLOAD_EXTRACT_TIMESTAMP ON)
FetchContent_MakeAvailable(imgui)
set(NTR_IMGUI_DIR ${imgui_SOURCE_DIR} CACHE INTERNAL "Dear ImGui sources (tools/release.py copies them into the SDK)")
add_library(ntr-ui STATIC
    ui/ui.cpp
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer3.cpp
)
target_include_directories(ntr-ui PUBLIC include ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_link_libraries(ntr-ui PUBLIC ntr-common SDL3::SDL3)

add_library(ntr-runtime STATIC
    src/achievements_game.cpp
    src/android.cpp
    src/arm7_card.cpp
    src/save_store.cpp
    src/arm7_input.cpp
    src/art2d.cpp
    src/arm7_nvram.cpp
    src/arm7_pm.cpp
    src/arm7_rtc.cpp
    src/arm7_sound.cpp
    src/native_sound.cpp
    src/arm7_wm.cpp
    src/versus.cpp
    src/versus_online.cpp
    src/wm_link.cpp
    src/wm_relay.cpp
    src/benchmark.cpp
    src/boot.cpp
    src/cpu.cpp
    src/dispatch.cpp
    src/bios.cpp
    src/diag.cpp
    src/discord.cpp
    src/sky.cpp
    src/fiber.cpp
    src/frame_dump.cpp
    src/game_digest.cpp
    src/game_files.cpp
    src/game_layer.cpp
    src/gpu2d.cpp
    src/gpu3d.cpp
    src/gpu3d_native.cpp
    src/hle.cpp
    src/match_ai.cpp
    src/match_ai_hooks.cpp
    src/match_rules.cpp
    src/match_chain.cpp
    src/match_brain.cpp
    src/closed_services.cpp
    src/button_play.cpp
    src/native_match.cpp
    src/native_game.cpp
    src/native_equipment.cpp
    src/native_shop.cpp
    src/native_train.cpp
    src/native_pass.cpp
    src/native_scout.cpp
    src/native_search.cpp
    src/native_techniques.cpp
    src/native_formation.cpp
    src/native_prematch.cpp
    src/native_stats.cpp
    src/native_order.cpp
    src/native_gains.cpp
    src/native_index.cpp
    src/native_blog.cpp
    src/native_records.cpp
    src/native_tally.cpp
    src/native_results.cpp
    src/native_help.cpp
    src/native_emblem.cpp
    src/native_binder.cpp
    src/native_bracket.cpp
    src/native_save.cpp
    src/native_relations.cpp
    src/native_shirts.cpp
    src/native_friendly.cpp
    src/native_join.cpp
    src/native_name.cpp
    src/native_title.cpp
    src/native_travel.cpp
    src/native_gallery.cpp
    src/native_extras.cpp
    src/native_osaka.cpp
    src/native_items.cpp
    src/native_team.cpp
    src/formations.cpp
    src/control_words.cpp
    src/dialogue_view.cpp
    src/field_map.cpp
    src/field_figures.cpp
    src/figure3d.cpp
    src/field_menu.cpp
    src/game_font.cpp
    src/game_settings.cpp
    src/wide_touch.cpp
    src/host.cpp
    src/host_native3d.cpp
    src/interp.cpp
    src/io.cpp
    src/irq.cpp
    src/memory.cpp
    src/mod_music.cpp
    src/mod_hooks.cpp
    src/mod_data.cpp
    src/mod_program.cpp
    src/mods.cpp
    src/mods_native.cpp
    src/mods_native_manifest.cpp
    src/ie1_online_hooks.cpp
    src/ie2_online_hooks.cpp
    src/online_session.cpp
    src/online_social.cpp
    src/online_start.cpp
    src/online_start_state.cpp
    src/online_state.cpp
    src/station.cpp
    src/station_guest.cpp
    src/station_script.cpp
    src/tournament.cpp
    src/tournament_draw.cpp
    src/ie1_sprite_sheet.cpp
    src/online_bridge.cpp
    src/pool.cpp
    src/pxi.cpp
    src/rom.cpp
    src/savestate.cpp
    src/speedrun_game.cpp
    src/task.cpp
    src/text_hd.cpp
    src/traced_letter.cpp
    src/word_picture.cpp
    src/window_text.cpp
    src/thread.cpp
    src/timing.cpp
    src/trace.cpp
    src/vram.cpp
)
target_include_directories(ntr-runtime PUBLIC include)
# -ffp-contract=off: on arm64, gcc would join a multiplication and an addition, and the 3D picture would not be a PC's.
target_compile_options(ntr-runtime PRIVATE $<$<CXX_COMPILER_ID:GNU,Clang>:-Wall -Wextra -ffp-contract=off>)

target_link_libraries(ntr-runtime PUBLIC ntr-common ntr-ui SDL3::SDL3)
if(WIN32)
    target_link_libraries(ntr-runtime PUBLIC ws2_32 bcrypt)
endif()
