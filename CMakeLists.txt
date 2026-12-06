cmake_minimum_required(VERSION 3.16)
project(PocketArcade C ASM)

if(NOT PSP)
    message(FATAL_ERROR "Configure this project with psp-cmake.")
endif()

# -O3 unrolls and inlines enough to add ~40KB of code for no visible gain.
set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG")
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(pocket_arcade src/main.c src/launcher.c src/draw.c src/audio.c src/audio_data.S src/rivals.c src/coil.c src/mote.c
    src/mote_skins.c src/tank.c src/board.c src/board_rules.c src/board_bot.c
    src/table_rules.c src/table_bot.c src/table_match.c src/cards.c src/card_rules.c)
target_compile_features(pocket_arcade PRIVATE c_std_99)
set_source_files_properties(src/audio_data.S PROPERTIES COMPILE_OPTIONS "-Wa,-I,${CMAKE_CURRENT_SOURCE_DIR}/src")
file(GLOB audio_clips CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/audio_data/*.ulaw")
set_source_files_properties(src/audio_data.S PROPERTIES OBJECT_DEPENDS "${audio_clips}")
target_compile_options(pocket_arcade PRIVATE -Wall -Wextra)
option(PERF_HUD "Show a frame timing overlay" OFF)
option(PERF_LOG "Record Slither performance to perf.txt" OFF)
if(PERF_HUD OR PERF_LOG)
    target_compile_definitions(pocket_arcade PRIVATE PERF_HUD)
endif()
target_link_libraries(pocket_arcade PRIVATE pspgu pspge pspdisplay pspctrl psppower psprtc pspaudio pspdebug m)
if(PERF_LOG)
    target_compile_definitions(pocket_arcade PRIVATE PERF_LOG)
    create_pbp_file(TARGET pocket_arcade TITLE "Pocket Arcade timing" BUILD_PRX)
else()
    create_pbp_file(TARGET pocket_arcade TITLE "Pocket Arcade" BUILD_PRX)
endif()
