# Roadtrip for the Nintendo 3DS. Needs devkitPro's 3ds-dev (devkitARM,
# libctru, citro3d, 3dstools). From the repository root:
#   /opt/devkitpro/portlibs/3ds/bin/arm-none-eabi-cmake -S platform/3ds -B build-3ds
#   make -C build-3ds
# gives build-3ds/Roadtrip.3dsx.
cmake_minimum_required(VERSION 3.16)
project(Roadtrip3DS C ASM)

if(NOT NINTENDO_3DS)
    message(FATAL_ERROR "Configure this with devkitPro's 3DS toolchain (arm-none-eabi-cmake).")
endif()

set(CMAKE_C_FLAGS_RELEASE "-O2 -DNDEBUG")
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release)
endif()

set(ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../..)
set(SRC ${ROOT}/src)

add_executable(roadtrip
    ${SRC}/main.c ${SRC}/launcher.c ${SRC}/puzzles.c ${SRC}/puzzle_rules.c ${SRC}/gem_rules.c ${SRC}/gem_game.c ${SRC}/mahjong_view.c ${SRC}/mahjong_modes.c ${SRC}/flow_modes.c ${SRC}/flow_view.c ${SRC}/warehouse_modes.c ${SRC}/warehouse_view.c ${SRC}/achievements.c ${SRC}/celebrate.c ${SRC}/blocks.c
    ${SRC}/runner.c ${SRC}/voidrun_world.c ${SRC}/voidrun_levels.c ${SRC}/slant.c ${SRC}/savestate.c
    ${SRC}/save_panel.c ${SRC}/sol_run.c ${SRC}/ui.c ${SRC}/locale.c ${SRC}/audio.c ${SRC}/audio_data.S ${SRC}/rivals.c
    ${SRC}/coil.c ${SRC}/mote.c ${SRC}/mote_skins.c ${SRC}/tank.c ${SRC}/board.c ${SRC}/board_rules.c ${SRC}/chess_match.c
    ${SRC}/board_bot.c ${SRC}/table_rules.c ${SRC}/table_bot.c ${SRC}/table_match.c ${SRC}/cards.c
    ${SRC}/card_rules.c ${SRC}/card_table.c ${SRC}/card_art.S ${SRC}/bench.c
    draw_3ds.c platform_3ds.c bottom_3ds.c)
target_compile_features(roadtrip PRIVATE c_std_99)
# include/ holds 3DS versions of the few PSP SDK headers the games include.
target_include_directories(roadtrip PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/include ${SRC})
target_compile_options(roadtrip PRIVATE -Wall -Wextra)
option(WIDE_TOP "Use the 800-column top screen on supported hardware" ON)
if(WIDE_TOP)
    target_compile_definitions(roadtrip PRIVATE WIDE_TOP)
endif()

set_source_files_properties(${SRC}/audio_data.S PROPERTIES COMPILE_OPTIONS "-Wa,-I,${SRC}")
file(GLOB audio_clips CONFIGURE_DEPENDS "${SRC}/audio_data/*.ulaw")
set_source_files_properties(${SRC}/audio_data.S PROPERTIES OBJECT_DEPENDS "${audio_clips}")
set_source_files_properties(${SRC}/card_art.S PROPERTIES COMPILE_OPTIONS "-Wa,-I,${SRC}")
file(GLOB card_art CONFIGURE_DEPENDS "${SRC}/card_art/*")
set_source_files_properties(${SRC}/card_art.S PROPERTIES OBJECT_DEPENDS "${card_art}")

ctr_add_shader_library(roadtrip_shaders vshader.v.pica)
dkp_add_embedded_binary_library(roadtrip_shader_data roadtrip_shaders)
target_link_libraries(roadtrip PRIVATE roadtrip_shader_data citro3d ctru m)

# -DBENCH=ON builds the benchmark instead: Roadtrip-bench.3dsx, which plays
# every game by itself and keeps its files apart, in sdmc:/3ds/Roadtrip-bench.
option(BENCH "Build the benchmark" OFF)
if(BENCH)
    target_compile_definitions(roadtrip PRIVATE BENCH)
    if(DEFINED BENCH_SECONDS)
        if(NOT BENCH_SECONDS MATCHES "^[1-9][0-9]*$" OR BENCH_SECONDS GREATER 120)
            message(FATAL_ERROR "BENCH_SECONDS must be an integer from 1 to 120")
        endif()
        target_compile_definitions(roadtrip PRIVATE BENCH_SECONDS=${BENCH_SECONDS})
    endif()
    set(APP_NAME "Roadtrip bench")
    set(APP_FILE Roadtrip-bench.3dsx)
else()
    set(APP_NAME "Roadtrip")
    set(APP_FILE Roadtrip.3dsx)
endif()
if(NOT WIDE_TOP)
    string(APPEND APP_NAME " 400px")
    string(REPLACE ".3dsx" "-400.3dsx" APP_FILE "${APP_FILE}")
endif()
ctr_generate_smdh(roadtrip.smdh
    NAME "${APP_NAME}"
    DESCRIPTION "22 games for the road"
    AUTHOR "Roadtrip"
    ICON ${ROOT}/assets/icon_3ds.png)
ctr_create_3dsx(roadtrip SMDH roadtrip.smdh OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/${APP_FILE})

# Roadtrip.cia, for installing to the HOME Menu with FBI. Needs makerom
# (github.com/3DSGuy/Project_CTR) and bannertool (github.com/diasurgical/
# bannertool) on the PATH or in ~/.local/ctr-tools; without them only the
# .3dsx is built. The banner art and chime come from tools/make_banner_3ds.py.
set(CIA_VERSION "0.12.3" CACHE STRING "Version written into the .cia (major.minor.micro)")
find_program(MAKEROM makerom HINTS $ENV{HOME}/.local/ctr-tools)
find_program(BANNERTOOL bannertool HINTS $ENV{HOME}/.local/ctr-tools)
if(MAKEROM AND BANNERTOOL AND NOT BENCH AND WIDE_TOP)
    if(NOT CIA_VERSION MATCHES "^[0-9]+[.][0-9]+[.][0-9]+$")
        message(FATAL_ERROR "CIA_VERSION must have the form major.minor.micro")
    endif()
    # A tool recipe changing is not enough for Make to rebuild an existing CIA.
    set(cia_version_file ${CMAKE_CURRENT_BINARY_DIR}/cia-version.txt)
    file(GENERATE OUTPUT "${cia_version_file}" CONTENT "${CIA_VERSION}\n")
    string(REPLACE "." ";" cia_parts "${CIA_VERSION}")
    list(GET cia_parts 0 cia_major)
    list(GET cia_parts 1 cia_minor)
    list(GET cia_parts 2 cia_micro)
    if(cia_major GREATER 63 OR cia_minor GREATER 63 OR cia_micro GREATER 15)
        message(FATAL_ERROR "CIA_VERSION exceeds the 3DS title version limits")
    endif()
    math(EXPR cia_expected "(${cia_major} << 10) | (${cia_minor} << 4) | ${cia_micro}")
    set(cia_output ${CMAKE_CURRENT_BINARY_DIR}/Roadtrip.cia)
    set(cia_temp ${CMAKE_CURRENT_BINARY_DIR}/Roadtrip.pending.cia)
    set(cia_check ${CMAKE_CURRENT_SOURCE_DIR}/verify_cia_version.cmake)
    set(cia_banner ${CMAKE_CURRENT_BINARY_DIR}/banner.bnr)
    add_custom_command(OUTPUT ${cia_banner}
        COMMAND ${BANNERTOOL} makebanner -i ${ROOT}/assets/banner_3ds.png -a ${ROOT}/assets/banner_3ds.wav -o ${cia_banner}
        DEPENDS ${ROOT}/assets/banner_3ds.png ${ROOT}/assets/banner_3ds.wav VERBATIM)
    add_custom_command(OUTPUT ${cia_output}
        COMMAND ${MAKEROM} -f cia -o ${cia_temp} -target t -exefslogo
                -elf $<TARGET_FILE:roadtrip> -rsf ${CMAKE_CURRENT_SOURCE_DIR}/roadtrip.rsf
                -icon ${CMAKE_CURRENT_BINARY_DIR}/roadtrip.smdh -banner ${cia_banner}
                -major ${cia_major} -minor ${cia_minor} -micro ${cia_micro}
        COMMAND ${CMAKE_COMMAND} -DCIA=${cia_temp} -DEXPECTED=${cia_expected} -P ${cia_check}
        COMMAND ${CMAKE_COMMAND} -E rename ${cia_temp} ${cia_output}
        DEPENDS roadtrip ${CMAKE_CURRENT_BINARY_DIR}/roadtrip.smdh ${cia_banner} ${CMAKE_CURRENT_SOURCE_DIR}/roadtrip.rsf ${cia_version_file} ${cia_check}
        VERBATIM)
    add_custom_target(cia ALL DEPENDS ${CMAKE_CURRENT_BINARY_DIR}/Roadtrip.cia)
    message(STATUS "Roadtrip.cia will be built (makerom and bannertool found)")
elseif(NOT BENCH AND WIDE_TOP)
    message(STATUS "Roadtrip.cia skipped: makerom or bannertool not found")
endif()
