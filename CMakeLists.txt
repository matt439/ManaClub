cmake_minimum_required(VERSION 3.26)
project(ManaClub VERSION 0.1.0 LANGUAGES CXX)

enable_testing()

set(MANACLUB_EXTRA_PACKS_DIR "" CACHE PATH
    "Optional sibling directory containing external franchise packs (each with pack.json)")
set(MANACLUB_ACTIVE_PACK "demo" CACHE STRING
    "Pack id loaded by default on startup")
set(MANACLUB_BUNDLE_ONLY_ACTIVE OFF CACHE BOOL
    "When ON, stage only MANACLUB_ACTIVE_PACK (ideal for single-pack web bundles)")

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
# directory immediately, and keep a custom target so every build refreshes it.
execute_process(
    COMMAND "${CMAKE_COMMAND}" ${manaclub_stage_args}
    RESULT_VARIABLE manaclub_stage_result
)
if(NOT manaclub_stage_result EQUAL 0)
    message(FATAL_ERROR
        "ManaClub: initial content staging failed (exit ${manaclub_stage_result}).")
endif()

add_custom_target(manaclub_stage_content ALL
    COMMAND "${CMAKE_COMMAND}" ${manaclub_stage_args}
    COMMENT "Staging ManaClub content and packs into ${MANACLUB_STAGED_CONTENT_DIR}"
    VERBATIM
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
