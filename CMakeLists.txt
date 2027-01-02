cmake_minimum_required(VERSION 3.26)
project(ManaClub VERSION 0.1.0 LANGUAGES CXX)

enable_testing()

option(MANACLUB_SANITIZERS
    "Enable ASan/UBSan instrumentation for native-null Debug sanitizer presets" OFF)
option(MANACLUB_FUZZERS
    "Build Clang libFuzzer parser harness targets (requires Clang)" OFF)
option(MANACLUB_USE_CCACHE
    "Enable sccache or ccache compiler caching when available" OFF)
option(MANACLUB_ENABLE_CLANG_TIDY
    "Run clang-tidy on ManaClub targets when clang-tidy is installed" OFF)

set(MANACLUB_CLANG_TIDY_CMD "")
if(MANACLUB_ENABLE_CLANG_TIDY)
    if(EMSCRIPTEN)
        message(WARNING
            "ManaClub: skipping clang-tidy on Emscripten builds because "
            "clang-tidy does not automatically inherit the wasm32 target/sysroot "
            "required for -fwasm-exceptions. Run clang-tidy on a native preset instead.")
    else()
        find_program(MANACLUB_CLANG_TIDY_PROGRAM NAMES clang-tidy)
        if(MANACLUB_CLANG_TIDY_PROGRAM)
            set(MANACLUB_CLANG_TIDY_CMD "${MANACLUB_CLANG_TIDY_PROGRAM}")
            message(STATUS
                "ManaClub: clang-tidy enabled via ${MANACLUB_CLANG_TIDY_PROGRAM}")
        else()
            message(WARNING
                "ManaClub: MANACLUB_ENABLE_CLANG_TIDY is ON, but clang-tidy was not found on PATH.")
        endif()
    endif()
endif()

set(manaclub_enable_pch_default ON)
if(MANACLUB_CLANG_TIDY_CMD)
    set(manaclub_enable_pch_default OFF)
endif()
option(MANACLUB_ENABLE_PCH
    "Enable layered precompiled headers on ManaClub libraries"
    ${manaclub_enable_pch_default})

set(MANACLUB_USE_PCH ${MANACLUB_ENABLE_PCH})
if(MANACLUB_USE_PCH AND MANACLUB_CLANG_TIDY_CMD)
    message(STATUS
        "ManaClub: disabling PCH automatically while clang-tidy is active "
        "(cached MANACLUB_ENABLE_PCH remains ${MANACLUB_ENABLE_PCH}).")
    set(MANACLUB_USE_PCH OFF)
endif()

if(MANACLUB_USE_CCACHE)
    find_program(MANACLUB_COMPILER_CACHE_PROGRAM NAMES sccache ccache)
    if(MANACLUB_COMPILER_CACHE_PROGRAM)
        set(CMAKE_CXX_COMPILER_LAUNCHER "${MANACLUB_COMPILER_CACHE_PROGRAM}")
        message(STATUS
            "ManaClub: compiler cache enabled via ${MANACLUB_COMPILER_CACHE_PROGRAM}")
        if(MSVC)
            # Replace /Zi and /ZI non-destructively (no CACHE ... FORCE) so
            # toggling MANACLUB_USE_CCACHE back to OFF preserves cached flags.
            foreach(msvc_flag_var IN ITEMS
                    CMAKE_CXX_FLAGS
                    CMAKE_CXX_FLAGS_DEBUG
                    CMAKE_CXX_FLAGS_RELWITHDEBINFO)
                if(DEFINED ${msvc_flag_var})
                    set(manaclub_msvc_flags "${${msvc_flag_var}}")
                    while(manaclub_msvc_flags MATCHES "(^|[ \t])/Z[iI]([ \t]|$)")
                        string(REGEX REPLACE "(^|[ \t])/Z[iI]([ \t]|$)" "\\1/Z7\\2"
                            manaclub_msvc_flags "${manaclub_msvc_flags}")
                    endwhile()
                    if(NOT manaclub_msvc_flags STREQUAL "${${msvc_flag_var}}")
                        set(${msvc_flag_var} "${manaclub_msvc_flags}")
                    endif()
                endif()
            endforeach()
            set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT
                "$<$<CONFIG:Debug,RelWithDebInfo>:Embedded>")
        endif()
    else()
        message(WARNING
            "ManaClub: MANACLUB_USE_CCACHE is ON, but neither sccache nor ccache "
            "was found on PATH. Continuing without compiler cache.")
    endif()
endif()

function(manaclub_enable_clang_tidy target_name)
    if(MANACLUB_ENABLE_CLANG_TIDY AND MANACLUB_CLANG_TIDY_CMD AND NOT EMSCRIPTEN AND TARGET "${target_name}")
        set_target_properties("${target_name}" PROPERTIES
            CXX_CLANG_TIDY "${MANACLUB_CLANG_TIDY_CMD}"
        )
    endif()
endfunction()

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
    if(NOT MANACLUB_SANITIZERS)
        message(FATAL_ERROR
            "MANACLUB_FUZZERS requires MANACLUB_SANITIZERS=ON so all fuzzed "
            "libraries are built with ASan/UBSan alongside libFuzzer coverage.")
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

if(EMSCRIPTEN)
    # Compile and link all targets (including external/labrador) with -Oz,
    # -fno-rtti, and -flto in Release builds to stay within the 1 MiB Brotli
    # WASM bundle budget with >= 150 KiB headroom.
    add_compile_options(
        "$<$<CONFIG:Release>:-Oz>"
        "$<$<CONFIG:Release>:-fno-rtti>"
        "$<$<CONFIG:Release>:-flto>"
    )
    add_link_options("$<$<CONFIG:Release>:-flto>")
endif()

add_subdirectory(external/labrador)
include("${CMAKE_CURRENT_SOURCE_DIR}/external/labrador/cmake/add_game.cmake")

# Deterministic build flags and MSVC enum-switch parity (/we4062) scoped to
# ManaClub targets (leaving external/labrador untouched; -Wshadow /
# -Wshadow=local parity is provided by labrador_strict_warnings).
include(CheckCXXCompilerFlag)
include(CMakePushCheckState)
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU" OR EMSCRIPTEN)
    cmake_push_check_state(RESET)
    set(CMAKE_REQUIRED_FLAGS "-Werror")
    check_cxx_compiler_flag("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=." MANACLUB_HAS_FILE_PREFIX_MAP)
    cmake_pop_check_state()
    if(MANACLUB_HAS_FILE_PREFIX_MAP)
        add_compile_options("-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.")
    endif()
elseif(MSVC)
    cmake_push_check_state(RESET)
    set(CMAKE_REQUIRED_FLAGS "/W4 /WX")
    check_cxx_compiler_flag("/d1trimfile:${CMAKE_SOURCE_DIR}/" MANACLUB_HAS_D1TRIMFILE)
    cmake_pop_check_state()
    if(MANACLUB_HAS_D1TRIMFILE)
        add_compile_options("$<$<CONFIG:Release>:/d1trimfile:${CMAKE_SOURCE_DIR}/>")
    endif()
    add_compile_options(/we4062)
    add_link_options(
        "$<$<CONFIG:Release>:/Brepro>"
        "$<$<CONFIG:Release>:/INCREMENTAL:NO>"
    )
endif()

set(MANACLUB_SOURCE_CONTENT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/content")
set(MANACLUB_STAGED_CONTENT_DIR "${CMAKE_BINARY_DIR}/staged_content")
set(MANACLUB_STAGED_CONTENT_STAMP "${MANACLUB_STAGED_CONTENT_DIR}/.stage.stamp")
set(MANACLUB_STAGED_EXEC_STAMP "${CMAKE_BINARY_DIR}/staged_content.exec.stamp")

set(manaclub_stage_args
    "-DSOURCE_CONTENT_DIR=${MANACLUB_SOURCE_CONTENT_DIR}"
    "-DEXTRA_PACKS_DIR=${MANACLUB_EXTRA_PACKS_DIR}"
    "-DACTIVE_PACK=${MANACLUB_ACTIVE_PACK}"
    "-DBUNDLE_ONLY_ACTIVE=${MANACLUB_BUNDLE_ONLY_ACTIVE}"
    "-DSTAGED_DIR=${MANACLUB_STAGED_CONTENT_DIR}"
    "-DEXEC_STAMP_FILE=${MANACLUB_STAGED_EXEC_STAMP}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/stage_content.cmake"
)

# Stage once at configure time so Emscripten preload packaging and tests see the
# directory immediately. Use a two-stamp custom command: staged_content.exec.stamp
# (OUTPUT) always updates so Ninja marks staging clean even when the hash is
# unchanged, while .stage.stamp (BYPRODUCTS) only updates on content changes so
# downstream preload/LINK_DEPENDS rules avoid unnecessary relinks.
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
    OUTPUT "${MANACLUB_STAGED_EXEC_STAMP}"
    BYPRODUCTS "${MANACLUB_STAGED_CONTENT_STAMP}"
    COMMAND "${CMAKE_COMMAND}" ${manaclub_stage_args}
    DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/stage_content.cmake"
        ${manaclub_content_inputs}
    COMMENT "Staging ManaClub content and packs into ${MANACLUB_STAGED_CONTENT_DIR}"
    VERBATIM
)

add_custom_target(manaclub_stage_content ALL
    DEPENDS "${MANACLUB_STAGED_EXEC_STAMP}"
)

add_custom_target(manaclub_check_layer_includes ALL
    COMMAND "${CMAKE_COMMAND}"
        "-DREPO_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/check_layer_includes.cmake"
    COMMENT "Checking ManaClub layer include walls"
    VERBATIM
)

find_program(MANACLUB_CLANG_FORMAT_PROGRAM NAMES clang-format)
if(MANACLUB_CLANG_FORMAT_PROGRAM)
    file(GLOB_RECURSE manaclub_format_sources
        RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
        CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/rules/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/rules/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/world/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/world/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/game/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/game/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/tools/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.h"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp"
    )
    list(SORT manaclub_format_sources COMPARE STRING CASE SENSITIVE)
    add_custom_target(manaclub_format_check
        COMMAND "${MANACLUB_CLANG_FORMAT_PROGRAM}" --dry-run --Werror
            ${manaclub_format_sources}
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        COMMENT "Checking C++ formatting with clang-format"
        VERBATIM
    )
else()
    add_custom_target(manaclub_format_check
        COMMAND "${CMAKE_COMMAND}" -E echo
            "manaclub_format_check: skipped (clang-format not found on PATH)"
        VERBATIM
    )
endif()

add_subdirectory(rules)
add_subdirectory(world)
add_dependencies(ManaClubRules manaclub_check_layer_includes)
add_dependencies(ManaClubWorld manaclub_check_layer_includes)
add_subdirectory(game)
if(NOT TARGET lodepng)
    find_package(lodepng CONFIG REQUIRED)
endif()
if(EMSCRIPTEN)
    add_executable(ManaClubStudioCore
        tools/studio_core.cpp
    )
    target_include_directories(ManaClubStudioCore PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_link_libraries(ManaClubStudioCore PRIVATE
        ManaClubPackLoader
        ManaClubWorld
        ManaClubRules
        lodepng
        labrador_strict_warnings
    )
    set_target_properties(ManaClubStudioCore PROPERTIES
        SUFFIX ".js"
    )
    target_link_options(ManaClubStudioCore PRIVATE
        "--no-entry"
        "-sNO_FILESYSTEM=0"
        "-sMODULARIZE=1"
        "-sEXPORT_ES6=1"
        "-sENVIRONMENT=web,worker"
        "-sEXPORTED_FUNCTIONS=_studio_validate_pack_json,_studio_solve_puzzles_json,_studio_run_quick_balance_json,_studio_scaffold_starter_pack_json,_studio_free_string,_malloc,_free"
        "-sEXPORTED_RUNTIME_METHODS=ccall,cwrap,UTF8ToString,stringToUTF8,lengthBytesUTF8"
        "-sALLOW_MEMORY_GROWTH=1"
        "-Oz"
        "-fno-rtti"
        "-flto"
    )
else()
    add_library(ManaClubStudioCoreLib STATIC
        tools/studio_core.cpp
    )
    target_include_directories(ManaClubStudioCoreLib PUBLIC
        "${CMAKE_CURRENT_SOURCE_DIR}"
    )
    target_link_libraries(ManaClubStudioCoreLib
        PUBLIC
            ManaClubPackLoader
            ManaClubWorld
            ManaClubRules
            lodepng
        PRIVATE
            labrador_strict_warnings
    )
    manaclub_enable_clang_tidy(ManaClubStudioCoreLib)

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
    manaclub_enable_clang_tidy(ManaClubBalanceTool)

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
    manaclub_enable_clang_tidy(ManaClubPackValidator)
endif()
add_subdirectory(tests)
