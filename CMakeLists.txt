cmake_minimum_required(VERSION 3.26)
project(ManaClub VERSION 0.1.0 LANGUAGES CXX)

enable_testing()

option(MANACLUB_SANITIZERS
    "Enable ASan/UBSan instrumentation for native-null Debug sanitizer presets" OFF)
option(MANACLUB_FUZZERS
    "Build Clang libFuzzer parser harness targets (requires Clang)" OFF)

# Labrador's sanitizers.cmake is guarded behind PROJECT_IS_TOP_LEVEL, so
# ManaClub enforces its own opt-in sanitizer policy before adding subdirectories.
if(MANACLUB_SANITIZERS)
    if(EMSCRIPTEN)
        message(FATAL_ERROR
            "MANACLUB_SANITIZERS is not supported on Emscripten builds.")
    endif()
    if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug"
       OR NOT LABRADOR_RENDER_BACKEND STREQUAL "null"
       OR NOT LABRADOR_AUDIO_BACKEND STREQUAL "null")
        message(FATAL_ERROR
            "MANACLUB_SANITIZERS requires a native-null Debug configuration "
            "(use --preset x64-debug-null-asan, linux-debug-null-asan, or macos-debug-null-asan).")
    endif()
    if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        if(NOT VCPKG_TARGET_TRIPLET STREQUAL "x64-windows-asan"
           OR NOT CMAKE_CXX_FLAGS MATCHES "/fsanitize=address"
           OR CMAKE_CXX_FLAGS_DEBUG MATCHES "/RTC")
            message(FATAL_ERROR
                "MANACLUB_SANITIZERS on MSVC requires VCPKG_TARGET_TRIPLET=x64-windows-asan, "
                "/fsanitize=address in CMAKE_CXX_FLAGS, and /RTC stripped from CMAKE_CXX_FLAGS_DEBUG. "
                "Use --preset x64-debug-null-asan.")
        endif()
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
        if(NOT CMAKE_CXX_FLAGS MATCHES "-fsanitize=address")
            add_compile_options(
                -fsanitize=address,undefined
                -fno-omit-frame-pointer
                -fno-sanitize-recover=all
            )
            add_link_options(-fsanitize=address,undefined)
        elseif(NOT CMAKE_CXX_FLAGS MATCHES "undefined")
            message(FATAL_ERROR
                "MANACLUB_SANITIZERS on Clang/GCC expects -fsanitize=address,undefined. "
                "Use --preset linux-debug-null-asan or macos-debug-null-asan.")
        endif()
    else()
        message(FATAL_ERROR
            "MANACLUB_SANITIZERS is unsupported for compiler '${CMAKE_CXX_COMPILER_ID}'.")
    endif()
endif()

if(MANACLUB_FUZZERS)
    if(EMSCRIPTEN OR NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        message(FATAL_ERROR
            "MANACLUB_FUZZERS requires a native Clang compiler with libFuzzer support.")
    endif()
endif()

set(MANACLUB_EXTRA_PACKS_DIR "" CACHE PATH
    "Optional sibling directory containing external franchise packs (each with pack.json)")
set(MANACLUB_ACTIVE_PACK "demo" CACHE STRING
    "Pack id loaded by default on startup")
set(manaclub_bundle_only_default OFF)
if(EMSCRIPTEN)
    set(manaclub_bundle_only_default ON)
endif()
set(MANACLUB_BUNDLE_ONLY_ACTIVE ${manaclub_bundle_only_default} CACHE BOOL
    "When ON, stage only MANACLUB_ACTIVE_PACK (ideal for single-pack web bundles)")
if(EMSCRIPTEN AND CMAKE_BUILD_TYPE STREQUAL "Release" AND NOT MANACLUB_BUNDLE_ONLY_ACTIVE)
    message(WARNING
        "ManaClub: enforcing MANACLUB_BUNDLE_ONLY_ACTIVE=ON for Emscripten Release single-pack web deployment.")
    set(MANACLUB_BUNDLE_ONLY_ACTIVE ON)
endif()

add_subdirectory(external/labrador)
include("${CMAKE_CURRENT_SOURCE_DIR}/external/labrador/cmake/add_game.cmake")

set(MANACLUB_SOURCE_CONTENT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/content")
set(MANACLUB_STAGED_CONTENT_DIR "${CMAKE_BINARY_DIR}/staged_content")

set(manaclub_stage_args
    "-DSOURCE_CONTENT_DIR=${MANACLUB_SOURCE_CONTENT_DIR}"
    "-DEXTRA_PACKS_DIR=${MANACLUB_EXTRA_PACKS_DIR}"
    "-DACTIVE_PACK=${MANACLUB_ACTIVE_PACK}"
    "-DBUNDLE_ONLY_ACTIVE=${MANACLUB_BUNDLE_ONLY_ACTIVE}"
    "-DSTAGED_DIR=${MANACLUB_STAGED_CONTENT_DIR}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/stage_content.cmake"
)

# Stage once at configure time so Emscripten preload packaging and tests see the
# directory immediately, and use an OUTPUT custom command producing .stage.stamp
# so Ninja refreshes staged_content (and relinks ManaClub.data) on the first
# build after any pack/content file changes.
execute_process(
    COMMAND "${CMAKE_COMMAND}" ${manaclub_stage_args}
    RESULT_VARIABLE manaclub_stage_result
)
if(NOT manaclub_stage_result EQUAL 0)
    message(FATAL_ERROR
        "ManaClub: initial content staging failed (exit ${manaclub_stage_result}).")
endif()

file(GLOB_RECURSE manaclub_content_inputs CONFIGURE_DEPENDS
    "${MANACLUB_SOURCE_CONTENT_DIR}/*"
)
if(NOT "${MANACLUB_EXTRA_PACKS_DIR}" STREQUAL "" AND
   EXISTS "${MANACLUB_EXTRA_PACKS_DIR}" AND
   IS_DIRECTORY "${MANACLUB_EXTRA_PACKS_DIR}")
    file(GLOB_RECURSE manaclub_extra_content_inputs CONFIGURE_DEPENDS
        "${MANACLUB_EXTRA_PACKS_DIR}/*"
    )
    list(APPEND manaclub_content_inputs ${manaclub_extra_content_inputs})
endif()

add_custom_command(
    OUTPUT "${MANACLUB_STAGED_CONTENT_DIR}/.stage.stamp"
    COMMAND "${CMAKE_COMMAND}" ${manaclub_stage_args}
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/stage_content.cmake"
        ${manaclub_content_inputs}
    COMMENT "Staging ManaClub content and packs into ${MANACLUB_STAGED_CONTENT_DIR}"
    VERBATIM
)

add_custom_target(manaclub_stage_content ALL
    DEPENDS "${MANACLUB_STAGED_CONTENT_DIR}/.stage.stamp"
)

add_subdirectory(rules)
add_subdirectory(world)
add_subdirectory(game)
if(NOT EMSCRIPTEN)
    add_executable(ManaClubBalanceTool
        tools/balance_sim.cpp
    )
    target_include_directories(ManaClubBalanceTool PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_link_libraries(ManaClubBalanceTool PRIVATE
        ManaClubPackLoader
        ManaClubWorld
        ManaClubRules
        labrador_strict_warnings
    )

    if(NOT TARGET lodepng)
        find_package(lodepng CONFIG REQUIRED)
    endif()
    add_executable(ManaClubPackValidator
        tools/pack_validator.cpp
    )
    target_include_directories(ManaClubPackValidator PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_link_libraries(ManaClubPackValidator PRIVATE
        ManaClubPackLoader
        ManaClubWorld
        ManaClubRules
        lodepng
        labrador_strict_warnings
    )
endif()
add_subdirectory(tests)
