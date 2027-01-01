# Enforces ManaClub's one-way module and internal-header boundaries:
#   - rules/:  reject any #include referencing engine/, external/labrador/engine/, game/, or world/
#   - world/:  reject any #include referencing engine/, external/labrador/engine/, game/, or rules/internal/
#   - game/, tools/, tests/: reject any #include referencing rules/internal/
#
# Modeled on external/labrador/cmake/check_engine_includes.cmake.
# Scans .h, .hpp, .hh, .hxx, .cpp, .cc, .cxx, and .inl files, normalizes case
# and slashes, joins backslash line continuations, strips inline block comments,
# and checks absolute include paths against forbidden repository directories.
# Macro/computed #include directives and multi-line block comments are outside
# this lightweight source lint.
#
# Run: cmake -DREPO_DIR=<checkout> -P cmake/check_layer_includes.cmake
cmake_minimum_required(VERSION 3.26)

if(NOT DEFINED REPO_DIR OR "${REPO_DIR}" STREQUAL "")
    get_filename_component(REPO_DIR "${CMAKE_CURRENT_LIST_DIR}" DIRECTORY)
endif()
if(NOT IS_DIRECTORY "${REPO_DIR}")
    message(FATAL_ERROR "check_layer_includes.cmake: REPO_DIR '${REPO_DIR}' is not a directory.")
endif()
file(REAL_PATH "${REPO_DIR}" REPO_DIR)

set(engine_dir "${REPO_DIR}/engine")
set(external_engine_dir "${REPO_DIR}/external/labrador/engine")
set(rules_internal_dir "${REPO_DIR}/rules/internal")
set(world_dir "${REPO_DIR}/world")
set(game_dir "${REPO_DIR}/game")

string(TOLOWER "${engine_dir}" engine_dir_lower)
string(TOLOWER "${external_engine_dir}" external_engine_dir_lower)
string(TOLOWER "${rules_internal_dir}" rules_internal_dir_lower)
string(TOLOWER "${world_dir}" world_dir_lower)
string(TOLOWER "${game_dir}" game_dir_lower)

set(offenders "")

function(manaclub_check_layer_dir layer_name forbid_engine_game forbid_world forbid_rules_internal)
    set(layer_dir "${REPO_DIR}/${layer_name}")
    if(NOT IS_DIRECTORY "${layer_dir}")
        message(FATAL_ERROR
            "check_layer_includes.cmake: required layer directory '${layer_dir}' is missing.")
    endif()

    file(GLOB_RECURSE layer_sources
        "${layer_dir}/*.h"
        "${layer_dir}/*.hpp"
        "${layer_dir}/*.hh"
        "${layer_dir}/*.hxx"
        "${layer_dir}/*.cpp"
        "${layer_dir}/*.cc"
        "${layer_dir}/*.cxx"
        "${layer_dir}/*.inl")
    list(SORT layer_sources COMPARE STRING CASE SENSITIVE)

    set(layer_offenders "")
    foreach(source IN LISTS layer_sources)
        get_filename_component(source_dir "${source}" DIRECTORY)
        file(RELATIVE_PATH relative_source "${REPO_DIR}" "${source}")
        file(READ "${source}" raw_source)
        # Join backslash-newline line continuations before scanning directives.
        string(REGEX REPLACE "\\\\[ \t]*\r?\n" "" raw_source "${raw_source}")
        string(REGEX MATCHALL "[^\n]*#[ \t]*include[^\n]*" include_candidates "${raw_source}")
        foreach(line IN LISTS include_candidates)
            string(REGEX REPLACE "^[\r\n]+" "" cleaned_line "${line}")
            # Strip inline /* ... */ comments on the candidate line.
            string(REGEX REPLACE "/\\*([^*]|\\*+[^*/])*\\*+/" " " cleaned_line "${cleaned_line}")
            if(NOT cleaned_line MATCHES "^[ \t]*#[ \t]*include[ \t]*([\"<])([^\">]+)[\">]")
                continue()
            endif()
            set(include_path "${CMAKE_MATCH_2}")
            string(REPLACE "\\" "/" include_path "${include_path}")
            cmake_path(IS_ABSOLUTE include_path absolute_include)

            set(normalized_include "${include_path}")
            cmake_path(NORMAL_PATH normalized_include)
            string(TOLOWER "${normalized_include}" normalized_include_lower)

            set(candidate_targets "")
            if(absolute_include)
                list(APPEND candidate_targets "${normalized_include_lower}")
            else()
                set(repo_target "${REPO_DIR}/${normalized_include}")
                cmake_path(NORMAL_PATH repo_target)
                string(TOLOWER "${repo_target}" repo_target_lower)
                set(source_relative_target "${source_dir}/${normalized_include}")
                cmake_path(NORMAL_PATH source_relative_target)
                string(TOLOWER "${source_relative_target}" source_relative_target_lower)
                list(APPEND candidate_targets
                    "${repo_target_lower}"
                    "${source_relative_target_lower}")
            endif()

            set(violation_reason "")

            if(forbid_engine_game)
                if(normalized_include_lower MATCHES "^(\\.\\./)*external/labrador/engine/")
                    set(violation_reason "external/labrador/engine/")
                elseif(normalized_include_lower MATCHES "^(\\.\\./)*engine/")
                    set(violation_reason "engine/")
                elseif(normalized_include_lower MATCHES "^(\\.\\./)*game/")
                    set(violation_reason "game/")
                else()
                    foreach(target_path IN LISTS candidate_targets)
                        cmake_path(IS_PREFIX external_engine_dir_lower "${target_path}" NORMALIZE targets_ext_engine)
                        cmake_path(IS_PREFIX engine_dir_lower "${target_path}" NORMALIZE targets_engine)
                        cmake_path(IS_PREFIX game_dir_lower "${target_path}" NORMALIZE targets_game)
                        if(targets_ext_engine)
                            set(violation_reason "external/labrador/engine/")
                        elseif(targets_engine)
                            set(violation_reason "engine/")
                        elseif(targets_game)
                            set(violation_reason "game/")
                        endif()
                    endforeach()
                endif()
            endif()

            if("${violation_reason}" STREQUAL "" AND forbid_world)
                if(normalized_include_lower MATCHES "^(\\.\\./)*world/")
                    set(violation_reason "world/")
                else()
                    foreach(target_path IN LISTS candidate_targets)
                        cmake_path(IS_PREFIX world_dir_lower "${target_path}" NORMALIZE targets_world)
                        if(targets_world)
                            set(violation_reason "world/")
                        endif()
                    endforeach()
                endif()
            endif()

            if("${violation_reason}" STREQUAL "" AND forbid_rules_internal)
                if(normalized_include_lower MATCHES "^(\\.\\./)*rules/internal/")
                    set(violation_reason "rules/internal/")
                else()
                    foreach(target_path IN LISTS candidate_targets)
                        cmake_path(IS_PREFIX rules_internal_dir_lower "${target_path}" NORMALIZE targets_internal)
                        if(targets_internal)
                            set(violation_reason "rules/internal/")
                        endif()
                    endforeach()
                endif()
            endif()

            if(NOT "${violation_reason}" STREQUAL "")
                string(STRIP "${line}" trimmed_line)
                list(APPEND layer_offenders
                    "${relative_source} (forbidden ${violation_reason})\n      ${trimmed_line}")
            endif()
        endforeach()
    endforeach()

    if(layer_offenders)
        set(combined "${offenders}")
        list(APPEND combined ${layer_offenders})
        set(offenders "${combined}" PARENT_SCOPE)
    endif()
endfunction()

#                               layer    engine/game  world  rules/internal
manaclub_check_layer_dir("rules"  TRUE   TRUE   FALSE)
manaclub_check_layer_dir("world"  TRUE   FALSE  TRUE)
manaclub_check_layer_dir("game"   FALSE  FALSE  TRUE)
manaclub_check_layer_dir("tools"  FALSE  FALSE  TRUE)
manaclub_check_layer_dir("tests"  FALSE  FALSE  TRUE)

if(offenders)
    list(JOIN offenders "\n    " report)
    message(FATAL_ERROR
        "ManaClub layer include wall violation(s) detected:\n"
        "    ${report}\n"
        "  Rules:\n"
        "    - rules/ may not include engine/, external/labrador/engine/, game/, or world/\n"
        "    - world/ may not include engine/, external/labrador/engine/, game/, or rules/internal/\n"
        "    - game/, tools/, and tests/ may not include rules/internal/")
endif()
