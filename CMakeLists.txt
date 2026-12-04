cmake_minimum_required(VERSION 3.16)
project(PocketArcade C)

if(NOT PSP)
    message(FATAL_ERROR "Configure this project with psp-cmake.")
endif()

# -O3 unrolls and inlines enough to add ~40KB of code for no visible gain.
set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG")
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

add_executable(pocket_arcade src/main.c src/draw.c src/coil.c src/mote.c src/mote_skins.c src/tank.c)
target_compile_features(pocket_arcade PRIVATE c_std_99)
target_compile_options(pocket_arcade PRIVATE -Wall -Wextra)
option(PERF_HUD "Show a frame timing overlay" OFF)
if(PERF_HUD)
    target_compile_definitions(pocket_arcade PRIVATE PERF_HUD)
endif()
target_link_libraries(pocket_arcade PRIVATE pspdisplay pspctrl psppower pspdebug m)
create_pbp_file(TARGET pocket_arcade TITLE "Pocket Arcade" BUILD_PRX)
