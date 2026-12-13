cmake_minimum_required(VERSION 3.25)
project(FTLRecomp VERSION 0.1.0 LANGUAGES C CXX)

if(VITA)
  include("${VITASDK}/share/vita.cmake")
elseif(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "FTLRecomp requires an x64 toolchain; use the windows-vs2026 preset")
elseif(NOT NINTENDO_SWITCH AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|amd64|x86_64|X86_64|x64)$" AND NOT CMAKE_GENERATOR_PLATFORM STREQUAL "x64")
  message(FATAL_ERROR "This project currently targets x86-64")
endif()
set(CMAKE_CONFIGURATION_TYPES "Debug;Release" CACHE STRING "Supported configurations" FORCE)
set(CMAKE_CXX_STANDARD 23)
if(NOT VITA AND "cxx_std_26" IN_LIST CMAKE_CXX_COMPILE_FEATURES)
  set(CMAKE_CXX_STANDARD 26)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# No C++ modules are used. Avoid unnecessary scanning and make the compilation
# database usable by clang-tidy without first building module-map response files.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)

if(NINTENDO_SWITCH)
  # SDL 3 with devkitPro's Switch backend (nx-mod/sdl3-nx), installed to a
  # prefix on CMAKE_PREFIX_PATH.
  find_package(SDL3 CONFIG REQUIRED)
else()
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
  set(SDL_TESTS OFF CACHE BOOL "" FORCE)
  add_subdirectory(third_party/SDL3-3.2.26 EXCLUDE_FROM_ALL)
endif()
set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
add_subdirectory(third_party/freetype-VER-2-13-3 EXCLUDE_FROM_ALL)
add_library(pugixml STATIC third_party/pugixml.cpp)
target_include_directories(pugixml SYSTEM PUBLIC third_party)
add_library(ftl_codecs STATIC src/image_decode.cpp src/vorbis_decode.c)
target_include_directories(ftl_codecs SYSTEM PRIVATE third_party)
add_executable(FTLRecomp
  src/main.cpp
  src/gamepad.cpp
  src/controller.cpp
  src/menu_nav.cpp
  src/run_nav.cpp
  src/image_prefetch.cpp
  src/perf_overlay.cpp
  src/log.cpp
  src/archive.cpp
  src/audio.cpp
  src/events.cpp
  src/run_travel.cpp
  src/run_rewards.cpp
  src/space.cpp
  src/blueprints.cpp
  src/hangar.cpp
  src/menu.cpp
  src/menu_profile.cpp
    src/menu_support.cpp
    src/menu_credits.cpp
    src/menu_stats.cpp
    src/tutorial.cpp
    src/run_tutorial.cpp
  src/render.cpp
  src/resources.cpp
  src/run_combat.cpp
  src/run_drones.cpp
  src/run_content_combat.cpp
    src/run_campaign.cpp
    src/run_campaign_map.cpp
  src/run_species.cpp
  src/run_combat_render.cpp
  src/run.cpp
  src/profile.cpp
  src/run_control.cpp
  src/run_dev.cpp
  src/run_dev_ui.cpp
    src/run_voyage.cpp
    src/run_management_info.cpp
    src/run_store.cpp
    src/run_inventory.cpp
    src/run_environment.cpp src/run_beacon_images.cpp
    src/run_sun_render.cpp
    src/run_pulsar.cpp
    src/run_beacon_ship.cpp
    src/run_event_effects.cpp
    src/run_advanced.cpp
    src/run_crew_ai.cpp
    src/run_persistence.cpp
    src/run_original_save.cpp
    src/original_save.cpp
  src/run_render.cpp
  src/run_neo_ui.cpp
  src/run_write_error.cpp
  src/settings.cpp
  src/travel.cpp
  src/ship_render.cpp
  src/ttf_font.cpp)
target_include_directories(FTLRecomp SYSTEM PRIVATE third_party)
target_link_libraries(FTLRecomp PRIVATE SDL3::SDL3-static freetype pugixml ftl_codecs)
if(VITA)
  # Optimize the per-tick simulation and draw paths for the Vita CPU.
  # Keep the large serialization and setup code size-optimized.
  set_source_files_properties(
    src/blueprints.cpp src/run.cpp src/run_control.cpp src/run_combat.cpp src/run_drones.cpp
    src/run_advanced.cpp src/run_crew_ai.cpp src/run_render.cpp
    src/run_combat_render.cpp src/ship_render.cpp src/render.cpp src/run_content_combat.cpp
    PROPERTIES COMPILE_OPTIONS "-O3;-mtune=cortex-a9")
  # GCC 15.2 emits an unconditional NEON loop load on empty targeting
  # vectors in advanceCombatAi during the second Flagship phase.
  set_property(SOURCE src/run_combat.cpp APPEND PROPERTY COMPILE_OPTIONS -fno-tree-vectorize)
  # In the pinned SDL, SDL_render.c owns renderer and texture lifetimes.
  # Only redirect its registry calls, leaving all other SDL users unchanged.
  set_source_files_properties(third_party/SDL3-3.2.26/src/render/SDL_render.c
    TARGET_DIRECTORY SDL3-static PROPERTIES SKIP_PRECOMPILE_HEADERS ON COMPILE_DEFINITIONS
    "SDL_ObjectValid=FTL_RenderObjectValid;SDL_SetObjectValid=FTL_SetRenderObjectValid")
  target_sources(SDL3-static PRIVATE vita/render_objects.c)
  target_sources(FTLRecomp PRIVATE vita/small_alloc.cpp)
  target_compile_options(FTLRecomp PRIVATE -ffunction-sections -fdata-sections -Wno-psabi)
  # vita-elf-create reads this symbol after the linker has discarded unused sections.
  target_link_options(FTLRecomp PRIVATE -Wl,--gc-sections,-u,sceUserMainThreadStackSize)
  # libstdc++ probes pthread_cancel for thread support and uses weak
  # references for condition variables. Pull these from the static SDK.
  target_link_options(FTLRecomp PRIVATE
    -Wl,-u,pthread_cancel,-u,pthread_once,-u,pthread_cond_wait,-u,pthread_cond_destroy,-u,pthread_cond_broadcast)
  target_link_libraries(FTLRecomp PRIVATE pthread m SceRtc_stub)
  find_package(Python3 COMPONENTS Interpreter REQUIRED)
  set(FTL_VITA_LIVEAREA_DIR "${CMAKE_BINARY_DIR}/sce_sys")
  set(FTL_VITA_ICON0 "${FTL_VITA_LIVEAREA_DIR}/icon0.png")
  set(FTL_VITA_BG "${FTL_VITA_LIVEAREA_DIR}/livearea/contents/bg.png")
  set(FTL_VITA_STARTUP "${FTL_VITA_LIVEAREA_DIR}/livearea/contents/startup.png")
  add_custom_command(
    OUTPUT "${FTL_VITA_ICON0}" "${FTL_VITA_BG}" "${FTL_VITA_STARTUP}"
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/scripts/fetch-vita-livearea.py"
      --out-dir "${FTL_VITA_LIVEAREA_DIR}"
      --cache-dir "${CMAKE_BINARY_DIR}/steam-art-cache"
    DEPENDS "${PROJECT_SOURCE_DIR}/scripts/fetch-vita-livearea.py"
    COMMENT "Fetching Steam FTL artwork and building Vita LiveArea assets"
    VERBATIM)
  vita_create_self(eboot.bin FTLRecomp STRIPPED)
  vita_create_vpk(ftl.vpk FTLV00001 eboot.bin
    NAME "FTL Recompiled"
    VERSION "01.00"
    FILE "${FTL_VITA_ICON0}" sce_sys/icon0.png
    FILE "${FTL_VITA_BG}" sce_sys/livearea/contents/bg.png
    FILE "${FTL_VITA_STARTUP}" sce_sys/livearea/contents/startup.png
    FILE "${PROJECT_SOURCE_DIR}/vita/sce_sys/livearea/contents/template.xml" sce_sys/livearea/contents/template.xml)
elseif(NINTENDO_SWITCH)
  # SDL's Switch video backend renders through Mesa (EGL + GLES2) on nouveau.
  target_link_libraries(FTLRecomp PRIVATE EGL GLESv2 glapi drm_nouveau nx m)
  target_compile_options(FTLRecomp PRIVATE -ffunction-sections)
  find_program(NX_NACPTOOL nacptool HINTS "$ENV{DEVKITPRO}/tools/bin" REQUIRED)
  find_program(NX_ELF2NRO elf2nro HINTS "$ENV{DEVKITPRO}/tools/bin" REQUIRED)
  set(FTL_NRO_ICON "${PROJECT_SOURCE_DIR}/switch/icon.jpg")
  set(FTL_NRO_ICON_ARG "")
  if(EXISTS "${FTL_NRO_ICON}")
    set(FTL_NRO_ICON_ARG "--icon=${FTL_NRO_ICON}")
  endif()
  add_custom_command(TARGET FTLRecomp POST_BUILD
    COMMAND "${NX_NACPTOOL}" --create "FTL: Faster Than Light" "Subset Games / FTLRecomp"
      "${PROJECT_VERSION}" "${PROJECT_SOURCE_DIR}/build/ftl.nacp"
    COMMAND "${NX_ELF2NRO}" "$<TARGET_FILE:FTLRecomp>" "${PROJECT_SOURCE_DIR}/build/ftl.nro"
      ${FTL_NRO_ICON_ARG} "--nacp=${PROJECT_SOURCE_DIR}/build/ftl.nacp"
    COMMENT "Packing build/ftl.nro"
    VERBATIM)
endif()
if(WIN32)
  # original_save.cpp: SHGetFolderPathW for the original game's save folder.
  target_link_libraries(FTLRecomp PRIVATE shell32)
  if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # Unoptimized JSON templates exceed the regular COFF section count.
    set_source_files_properties(src/run_persistence.cpp PROPERTIES COMPILE_OPTIONS -Wa,-mbig-obj)
  endif()
endif()
if(NOT VITA)
  set(FTL_EXECUTABLE_NAME "FTLRecomp" CACHE STRING "Native executable basename")
  set_target_properties(FTLRecomp PROPERTIES
    OUTPUT_NAME "${FTL_EXECUTABLE_NAME}"
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/build/$<CONFIG>"
    PDB_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/build/$<CONFIG>")
endif()
if(MSVC)
  # VS 2026 exposes newer features through latest mode. This is not a
  # declaration of complete C++26 conformance; portable code requires C++23.
  target_compile_options(FTLRecomp PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/std:c++latest>)
  target_compile_options(FTLRecomp PRIVATE /W4 /permissive- /Zc:__cplusplus /utf-8 /bigobj)
else()
  target_compile_options(FTLRecomp PRIVATE -Wall -Wextra -Wpedantic)
endif()

option(FTL_WARNINGS_AS_ERRORS "Treat first-party compiler warnings as errors" OFF)
if(FTL_WARNINGS_AS_ERRORS)
  if(MSVC)
    target_compile_options(FTLRecomp PRIVATE /WX)
  else()
    target_compile_options(FTLRecomp PRIVATE -Werror)
  endif()
endif()
# ftl_codecs instantiates vendored single-header libraries and deliberately does
# not inherit FTLRecomp's warning-as-error policy. Its wrappers are still linted.

# The tools/ folder (format, lint and test scripts) is not in the public tree.
if(NOT EXISTS "${PROJECT_SOURCE_DIR}/tools" OR NINTENDO_SWITCH OR VITA)
  set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
endif()
find_package(Python3 COMPONENTS Interpreter)
add_custom_target(format-check
  COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/code_quality.py" format
  WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" VERBATIM)
add_custom_target(format
  COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/code_quality.py" format --fix
  WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" VERBATIM)
if(NOT VITA AND NOT NINTENDO_SWITCH AND Python3_FOUND)
  # Gamepad navigation tests over JSON automation. Set FTL_DATA to the path
  # of an ftl.dat before building this target.
  add_custom_target(controller-test
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tests/controller_test.py"
      --exe "$<TARGET_FILE:FTLRecomp>"
    DEPENDS FTLRecomp
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" USES_TERMINAL VERBATIM)
endif()
if(CMAKE_EXPORT_COMPILE_COMMANDS)
  add_custom_target(lint
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/code_quality.py"
      lint --build-dir "${CMAKE_BINARY_DIR}"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" VERBATIM)
endif()

include(CTest)
if(BUILD_TESTING)
  add_executable(P10MapSeeds tools/test_p10_map_seeds.cpp src/travel.cpp)
  # travel.cpp parses prepared beacon events with pugixml.
  target_link_libraries(P10MapSeeds PRIVATE pugixml)
  if(NOT WIN32)
    find_package(Threads REQUIRED)
    target_link_libraries(P10MapSeeds PRIVATE Threads::Threads)
  endif()
  target_include_directories(P10MapSeeds PRIVATE src)
  target_include_directories(P10MapSeeds SYSTEM PRIVATE third_party)
  target_include_directories(P10MapSeeds SYSTEM PRIVATE $<TARGET_PROPERTY:SDL3::SDL3-static,INTERFACE_INCLUDE_DIRECTORIES>)
  set_target_properties(P10MapSeeds PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/build/$<CONFIG>"
    PDB_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/build/$<CONFIG>")
  if(MSVC)
    target_compile_options(P10MapSeeds PRIVATE /std:c++latest /W4 /permissive- /Zc:__cplusplus /utf-8)
  else()
    target_compile_options(P10MapSeeds PRIVATE -Wall -Wextra -Wpedantic)
  endif()
  if(FTL_WARNINGS_AS_ERRORS)
    if(MSVC)
      target_compile_options(P10MapSeeds PRIVATE /WX)
    else()
      target_compile_options(P10MapSeeds PRIVATE -Werror)
    endif()
  endif()
  # Preserve platform-specific replay evidence on the shared checkout.
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(FTL_TEST_ARTIFACT_ROOT "${PROJECT_SOURCE_DIR}/build/Linux/$<CONFIG>/test-artifacts")
  else()
    set(FTL_TEST_ARTIFACT_ROOT "${PROJECT_SOURCE_DIR}/build/$<CONFIG>/test-artifacts")
  endif()
  add_test(NAME p10_hard_map_10000_seeds
    COMMAND "$<TARGET_FILE:P10MapSeeds>" --start 0 --count 10000 --threads 1
      --output "${FTL_TEST_ARTIFACT_ROOT}/P10/hard-map-seeds-ctest.json"
    CONFIGURATIONS Debug)
  set_tests_properties(p10_hard_map_10000_seeds PROPERTIES LABELS "P10;stress" TIMEOUT 3600)
  add_test(NAME automation_bootstrap
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_automation.py"
      --exe "$<TARGET_FILE:FTLRecomp>" --data "${PROJECT_SOURCE_DIR}/build/$<CONFIG>/ftl.dat")
  add_test(NAME research_foundation
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_foundation.py")
  add_test(NAME rendered_menu
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_menu.py"
      --exe "$<TARGET_FILE:FTLRecomp>" --data "${PROJECT_SOURCE_DIR}/build/$<CONFIG>/ftl.dat" --output "${FTL_TEST_ARTIFACT_ROOT}/P01")
  add_test(NAME rendered_hangar
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_hangar.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P02/replay")
  add_test(NAME rendered_launch
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_run.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P03/ctest")
  add_test(NAME rendered_live_ship
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_live_ship.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P04/ctest")
  add_test(NAME rendered_travel
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_travel.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P05/ctest")
  add_test(NAME independent_time
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_time.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/timing/cadence")
  set_tests_properties(independent_time PROPERTIES TIMEOUT 300)
  add_test(NAME first_complete_fight
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_combat.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P06/ctest" --parts 8)
  add_test(NAME combat_checkpoint_integrity
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p06_closeout.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P06/checkpoint-integrity")
  add_test(NAME combat_authored_rewards
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p06_rewards.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P06/authored-rewards")
  add_test(NAME battery_allocation
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_battery.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P06/battery-ctest")
  add_test(NAME developer_commands
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_dev_commands.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/dev-console/ctest")
  add_test(NAME developer_tabbed_ui
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_dev_ui.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/dev-ui/ctest")
  # Original-game continue.sav export (docs/research/original-save-format/).
  add_test(NAME original_save_export
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_original_save.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/original-save/ctest")
  set_tests_properties(original_save_export PROPERTIES TIMEOUT 300)
  add_test(NAME voyage_transactions
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_voyage.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P07-P08/ctest")
  add_test(NAME native_persistence_integrity
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_persistence.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P08/persistence")
  set_tests_properties(native_persistence_integrity PROPERTIES TIMEOUT 300)
  add_test(NAME p08_controls
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p08_controls.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P08/controls")
  set_tests_properties(p08_controls PROPERTIES TIMEOUT 300)
  add_test(NAME p08_credits
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p08_credits.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P08/credits")
  set_tests_properties(p08_credits PROPERTIES TIMEOUT 120)
  add_test(NAME p08_statistics
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p08_stats.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P08/p08_statistics")
  set_tests_properties(p08_statistics PROPERTIES TIMEOUT 180)
  add_test(NAME p08_tutorial
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p08_tutorial.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P08/p08_tutorial")
  set_tests_properties(p08_tutorial PROPERTIES TIMEOUT 300)
  add_test(NAME p08_tutorial_lifecycle
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p08_tutorial_lifecycle.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P08/p08_tutorial_lifecycle")
  set_tests_properties(p08_tutorial_lifecycle PROPERTIES TIMEOUT 120)
  add_test(NAME p08_options
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p08_options.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P08/p08_options")
  set_tests_properties(p08_options PROPERTIES TIMEOUT 180)
  add_test(NAME p07_ship_transactions
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p07_transactions.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P07/transactions")
  add_test(NAME p07_inventory_store
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p07_inventory_store.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P07/stores")
  add_test(NAME p07_travel
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p07_travel.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P07/travel")
  add_test(NAME p07_first_sector_replay
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p07_travel.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P07/first-sector" --full-replay-only --seed 2)
  add_test(NAME p07_first_sector_replay_advanced
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p07_travel.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P07/first-sector-advanced" --full-replay-only --seed 3 --advanced)
  set_tests_properties(p07_ship_transactions p07_inventory_store p07_travel p07_first_sector_replay p07_first_sector_replay_advanced PROPERTIES TIMEOUT 600)
  add_test(NAME advanced_systems
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_advanced.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P09/ctest")
  foreach(suite p07_hud_hover p07_original_store_pairs p07_warning_ui p07_weapon_shield_visual
          p08_popup p08_progression_live p10_settings p10_store_access fire_presentation
          travel_visual_states)
    add_test(NAME ${suite}
      COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_${suite}.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/misc/${suite}")
  endforeach()
  set_tests_properties(p07_warning_ui p07_weapon_shield_visual p08_popup p08_progression_live
    p10_settings p10_store_access fire_presentation PROPERTIES TIMEOUT 120)
  set_tests_properties(p07_hud_hover p07_original_store_pairs travel_visual_states PROPERTIES TIMEOUT 180)
  add_test(NAME menu_timing
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_menu_timing.py" --exe "$<TARGET_FILE:FTLRecomp>" --data "${PROJECT_SOURCE_DIR}/build/$<CONFIG>/ftl.dat" --output "${FTL_TEST_ARTIFACT_ROOT}/misc/menu_timing/result.json")
  set_tests_properties(menu_timing PROPERTIES TIMEOUT 60)
  # Compiles src/profile.cpp itself with the Visual Studio LLVM clang++.
  add_test(NAME p08_progression
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p08_progression.py" --output "${FTL_TEST_ARTIFACT_ROOT}/misc/p08_progression")
  set_tests_properties(p08_progression PROPERTIES TIMEOUT 180)
  # Plays the title music through the default audio device (exclude with -LE audio).
  add_test(NAME language
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_language.py" --exe "$<TARGET_FILE:FTLRecomp>" --data "${PROJECT_SOURCE_DIR}/build/$<CONFIG>/ftl.dat" --output "${FTL_TEST_ARTIFACT_ROOT}/misc/language")
  set_tests_properties(language PROPERTIES TIMEOUT 120 LABELS "audio")
  foreach(suite drones advanced content enemy shards)
    add_test(NAME p09_${suite}
      COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p09_${suite}.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P09/p09_${suite}")
  endforeach()
  set_tests_properties(p09_advanced p09_enemy PROPERTIES TIMEOUT 180)
  set_tests_properties(p09_content p09_shards PROPERTIES TIMEOUT 300)
  set_tests_properties(p09_drones PROPERTIES TIMEOUT 600)
  # Parity audit of 4 October 2026 (docs/in-progress/PARITY-AUDIT-2026-10-04.md):
  # one suite per area pins each audited row's original behaviour.
  foreach(area systems environment crew weapons drones world)
    add_test(NAME audit_${area}
      COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_audit_${area}.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/audit/${area}")
  endforeach()
  set_tests_properties(audit_systems audit_environment audit_crew audit_weapons audit_drones
    audit_world PROPERTIES LABELS "audit")
  set_tests_properties(audit_environment PROPERTIES TIMEOUT 300)
  set_tests_properties(audit_systems audit_weapons audit_world PROPERTIES TIMEOUT 600)
  # Found while repairing the suites (audit rows 101-102).
  add_test(NAME mind_control
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_mind_control.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/misc/mind_control")
  add_test(NAME map_events
    COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_map_events.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/misc/map_events")
  set_tests_properties(mind_control PROPERTIES TIMEOUT 600)
  set_tests_properties(map_events PROPERTIES TIMEOUT 120)
  foreach(suite losses terminal boarding hacking campaign)
    add_test(NAME p10_${suite}
      COMMAND "${Python3_EXECUTABLE}" "${PROJECT_SOURCE_DIR}/tools/test_p10_${suite}.py" --exe "$<TARGET_FILE:FTLRecomp>" --output "${FTL_TEST_ARTIFACT_ROOT}/P10/${suite}")
  endforeach()
  set_tests_properties(p10_losses PROPERTIES TIMEOUT 120)
  set_tests_properties(p10_terminal PROPERTIES TIMEOUT 600)
  set_tests_properties(p10_boarding PROPERTIES TIMEOUT 900)
  set_tests_properties(p10_hacking PROPERTIES TIMEOUT 1200)
  # The full campaign replay takes about 45 minutes (exclude with -LE stress).
  set_tests_properties(p10_campaign PROPERTIES TIMEOUT 3600 LABELS "P10;stress")
  set_tests_properties(audit_crew PROPERTIES TIMEOUT 900)
  set_tests_properties(audit_drones PROPERTIES TIMEOUT 1500)
  # Since 5 October 2026 the suite runs its check groups in eight parallel game
  # processes (--parts 8, about 90 s on this machine), automation renders only
  # frames that are read, and the cadence matrix sends batched advance_time
  # requests. Windows retains 600 s because this machine is shared and a loaded
  # desktop stretches every part. This is an infrastructure allowance only: no
  # simulation timing, assertion or expected pixel changes with it.
  # 29 September parallel closeout: the mounted-workspace Linux Debug replay
  # exceeded 600 s under concurrent platform gates, without an assertion failure.
  # Allow 1200 s for its larger replay/JSON transport; simulation gates are unchanged.
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set_tests_properties(first_complete_fight PROPERTIES TIMEOUT 1200)
  else()
    set_tests_properties(first_complete_fight PROPERTIES TIMEOUT 600)
  endif()
  set_tests_properties(rendered_travel PROPERTIES TIMEOUT 120)
  set_tests_properties(rendered_live_ship PROPERTIES TIMEOUT 120)
  set_tests_properties(rendered_menu PROPERTIES TIMEOUT 60)
  set_tests_properties(rendered_hangar PROPERTIES TIMEOUT 120)
  set_tests_properties(rendered_launch PROPERTIES TIMEOUT 120)
endif()
