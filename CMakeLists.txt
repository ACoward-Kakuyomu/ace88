cmake_minimum_required(VERSION 4.2)
project(ace88 VERSION 1.0.1 LANGUAGES CXX)

add_library(ace88_z80 STATIC src/core/z80.cpp)
target_compile_features(ace88_z80 PUBLIC cxx_std_20)
target_include_directories(ace88_z80 SYSTEM PUBLIC third_party/chips)
target_include_directories(ace88_z80 PUBLIC src/core)

add_library(ace88_ymfm STATIC
    third_party/ymfm/ymfm_opn.cpp
    third_party/ymfm/ymfm_adpcm.cpp
    third_party/ymfm/ymfm_ssg.cpp
)
target_compile_features(ace88_ymfm PRIVATE cxx_std_20)
target_include_directories(ace88_ymfm SYSTEM PUBLIC third_party/ymfm)

add_library(ace88_core STATIC
    src/core/machine.cpp
    src/core/text_display.cpp
    src/core/graphics_display.cpp
    src/core/d88.cpp
    src/core/disk_subsystem.cpp
    src/core/floppy_controller.cpp
    src/core/sound.cpp
    src/core/rhythm_rom.cpp
)
target_include_directories(ace88_core PUBLIC src/core)
target_link_libraries(ace88_core PUBLIC ace88_z80 PRIVATE ace88_ymfm)

add_executable(ace88-rhythm-rom src/tools/rhythm_rom_main.cpp)
target_link_libraries(ace88-rhythm-rom PRIVATE ace88_core)

enable_testing()
add_executable(z80_smoke tests/z80_smoke.cpp)
target_link_libraries(z80_smoke PRIVATE ace88_z80)
add_test(NAME z80_smoke COMMAND z80_smoke)

add_executable(m1_machine tests/m1_machine.cpp)
target_link_libraries(m1_machine PRIVATE ace88_core)
add_test(NAME m1_banks COMMAND m1_machine banks)
add_test(NAME ma_extended_ram COMMAND m1_machine ma-ram)
add_test(NAME ma_dictionary COMMAND m1_machine ma-dictionary)
add_test(NAME m1_timing COMMAND m1_machine timing)
add_test(NAME m7_basic_modes COMMAND m1_machine modes)

add_executable(m2_machine tests/m2_machine.cpp)
target_link_libraries(m2_machine PRIVATE ace88_core)
add_test(NAME m2_text COMMAND m2_machine text)
add_test(NAME m7_mode_dma COMMAND m2_machine mode-dma)
add_test(NAME v1s_dma_wait COMMAND m2_machine dma-wait)
add_test(NAME m2_keyboard COMMAND m2_machine keyboard)
add_test(NAME m2_interrupts COMMAND m2_machine interrupts)
add_test(NAME m7_calendar COMMAND m2_machine calendar)

add_executable(m3_machine tests/m3_machine.cpp)
target_link_libraries(m3_machine PRIVATE ace88_core)
add_test(NAME m3_alu COMMAND m3_machine alu)
add_test(NAME m3_color COMMAND m3_machine color)
add_test(NAME m3_mono COMMAND m3_machine mono)
add_test(NAME m7_raster_switch COMMAND m3_machine raster)
add_test(NAME m7_kanji_gvram COMMAND m3_machine kanji)

add_executable(m4_machine tests/m4_machine.cpp)
target_link_libraries(m4_machine PRIVATE ace88_core)
add_test(NAME m4_pio COMMAND m4_machine pio)
add_test(NAME m4_d88 COMMAND m4_machine d88)
add_test(NAME m4_disk COMMAND m4_machine disk)
add_test(NAME m4_fdc COMMAND m4_machine fdc)
add_test(NAME ma_fdc COMMAND m4_machine ma-fdc)

add_executable(m5_machine tests/m5_machine.cpp)
target_link_libraries(m5_machine PRIVATE ace88_core)
add_test(NAME m5_audio COMMAND m5_machine audio)
add_test(NAME m7_beep COMMAND m5_machine beep)
add_test(NAME m7_audio_input COMMAND m5_machine audio-input)
add_test(NAME m5_timers COMMAND m5_machine timers)
add_test(NAME m5_interrupts COMMAND m5_machine interrupts)
add_test(NAME m5_rhythm COMMAND m5_machine rhythm)

# File loading and host time can be tested without SDL.
add_library(ace88_host STATIC src/frontend/rom_files.cpp src/frontend/audio_resampler.cpp src/frontend/ui_text.cpp)
target_include_directories(ace88_host PUBLIC src/frontend)
target_link_libraries(ace88_host PUBLIC ace88_core)
if(MSVC)
    target_compile_options(ace88_host PUBLIC "$<$<COMPILE_LANGUAGE:CXX>:/utf-8>")
endif()

add_executable(m6_host tests/m6_host.cpp)
target_link_libraries(m6_host PRIVATE ace88_host)
add_test(NAME m6_roms COMMAND m6_host roms)
add_test(NAME rom_discovery COMMAND m6_host rom-discovery)
add_test(NAME m6_clock COMMAND m6_host clock)
add_test(NAME m7_audio_resampling COMMAND m6_host audio-resampling)
add_test(NAME m6_boot_switch COMMAND m6_host switch)
add_test(NAME ma_extended_ram_reset COMMAND m6_host ma-ram-reset)
add_test(NAME m7_disk_files COMMAND m6_host disk-files)
add_test(NAME ma_disk_files COMMAND m6_host ma-disk-files)

option(ACE88_BUILD_FRONTEND "Build the SDL3 frontend" OFF)
if(ACE88_BUILD_FRONTEND)
    find_package(SDL3 3.4.20 EXACT CONFIG REQUIRED COMPONENTS SDL3-shared)
    set(sdl_root "${SDL3_DIR}/..")
    file(STRINGS "${sdl_root}/.git-hash" sdl_commit LIMIT_COUNT 1)
    if(NOT sdl_commit STREQUAL "f00dc919ca35b9756316e86c4777392de442f9b2")
        message(FATAL_ERROR "Use the official SDL 3.4.20 VC development package.")
    endif()

    add_library(ace88_sdl STATIC src/frontend/sdl_frontend.cpp src/frontend/disk_menu.cpp src/frontend/localization.cpp)
    target_include_directories(ace88_sdl PUBLIC src/frontend)
    target_link_libraries(ace88_sdl PUBLIC ace88_host SDL3::SDL3-shared)
    if(WIN32)
        target_link_libraries(ace88_sdl PRIVATE comctl32)
    endif()

    add_executable(ace88 src/frontend/main.cpp src/frontend/disk_dialog.cpp)
    target_link_libraries(ace88 PRIVATE ace88_host ace88_sdl)
    if(WIN32)
        set_target_properties(ace88 PROPERTIES WIN32_EXECUTABLE TRUE)
        enable_language(RC)
        configure_file(src/frontend/ace88.rc.in ace88.rc @ONLY)
        target_sources(ace88 PRIVATE src/frontend/about_dialog.cpp "${CMAKE_CURRENT_BINARY_DIR}/ace88.rc")
        target_link_libraries(ace88 PRIVATE comdlg32 shell32 version)
    endif()
    add_custom_command(TARGET ace88 POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE:SDL3::SDL3-shared>" "$<TARGET_FILE_DIR:ace88>"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${sdl_root}/LICENSE.txt" "$<TARGET_FILE_DIR:ace88>/SDL3-LICENSE.txt"
        VERBATIM)

    add_executable(m6_sdl tests/m6_sdl.cpp)
    target_link_libraries(m6_sdl PRIVATE ace88_sdl)
    # Both test and app are in the same configuration directory as the DLL.
    add_dependencies(m6_sdl ace88)
    add_test(NAME m6_sdl COMMAND m6_sdl)
    set_tests_properties(m6_sdl PROPERTIES
        ENVIRONMENT "SDL_VIDEO_DRIVER=dummy;SDL_AUDIO_DRIVER=dummy")
    if(WIN32)
        add_test(NAME windows_resources COMMAND powershell.exe -NoProfile -NonInteractive
            -ExecutionPolicy Bypass -File "${CMAKE_CURRENT_SOURCE_DIR}/tests/windows_resources.ps1"
            "$<TARGET_FILE:ace88>" "${PROJECT_VERSION}")
        add_test(NAME m7_windows_menu COMMAND m6_sdl)
        set_tests_properties(m7_windows_menu PROPERTIES
            ENVIRONMENT "SDL_VIDEO_DRIVER=windows;SDL_RENDER_DRIVER=software;SDL_AUDIO_DRIVER=dummy"
            TIMEOUT 30)
    endif()
    add_test(NAME m6_cli_help COMMAND ace88 --help)
endif()
