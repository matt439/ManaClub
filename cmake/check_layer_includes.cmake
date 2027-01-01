# Enforces ManaClub's one-way module and internal-header boundaries:
#   - rules/:  reject any #include referencing engine/, game/, or world/
#   - world/:  reject any #include referencing engine/, game/, or rules/internal/
#   - game/, tools/, tests/: reject any #include referencing rules/internal/
#
# Modeled on external/labrador/cmake/check_engine_includes.cmake.
# Only literal single-line, forward-slash (or backslash-normalized) #include
# directives in .h and .cpp files are scanned.
#
# Run: cmake -DREPO_DIR=<checkout> -P cmake/check_layer_includes.cmake
cmake_minimum_required(VERSION 3.26)

if(NOT DEFINED REPO_DIR OR "${REPO_DIR}" STREQUAL "")
    get_filename_component(REPO_DIR "${CMAKE_CURRENT_LIST_DIR}" DIRECTORY)
endif()
file(REAL_PATH "${REPO_DIR}" REPO_DIR)

set(engine_dir "${REPO_DIR}/engine")
set(rules_dir "${REPO_DIR}/rules")
set(rules_internal_dir "${REPO_DIR}/rules/internal")
set(world_dir "${REPO_DIR}/world")
set(game_dir "${REPO_DIR}/game")

set(offenders "")

function(manaclub_check_layer_dir layer_name forbid_engine_game forbid_world forbid_rules_internal)
    set(layer_dir "${REPO_DIR}/${layer_name}")
    if(NOT IS_DIRECTORY "${layer_dir}")
        return()
    endif()

    file(GLOB_RECURSE layer_sources "${layer_dir}/*.h" "${layer_dir}/*.cpp")
    list(SORT layer_sources COMPARE STRING CASE SENSITIVE)

    set(layer_offenders "")
    foreach(source IN LISTS layer_sources)
        get_filename_component(source_dir "${source}" DIRECTORY)
        file(RELATIVE_PATH relative_source "${REPO_DIR}" "${source}")
        file(STRINGS "${source}" includes
            REGEX "^[ \t]*#[ \t]*include[ \t]*[\"<][^\">]+[\">]")
        foreach(line IN LISTS includes)
            string(REGEX MATCH "([\"<])([^\">]+)[\">]" ignored "${line}")
            set(include_path "${CMAKE_MATCH_2}")
            string(REPLACE "\\" "/" include_path "${include_path}")
            cmake_path(IS_ABSOLUTE include_path absolute_include)
            if(absolute_include)
                continue()
            endif()

            set(normalized_include "${include_path}")
            cmake_path(NORMAL_PATH normalized_include)

            set(repo_target "${REPO_DIR}/${normalized_include}")
            cmake_path(NORMAL_PATH repo_target)
            set(source_relative_target "${source_dir}/${normalized_include}")
            cmake_path(NORMAL_PATH source_relative_target)

            set(violation_reason "")

            if(forbid_engine_game)
                if(normalized_include MATCHES "^(\\.\\./)*engine/")
                    set(violation_reason "engine/")
                elseif(normalized_include MATCHES "^(\\.\\./)*game/")
                    set(violation_reason "game/")
                else()
                    foreach(target_path IN ITEMS "${repo_target}" "${source_relative_target}")
                        cmake_path(IS_PREFIX engine_dir "${target_path}" NORMALIZE targets_engine)
                        cmake_path(IS_PREFIX game_dir "${target_path}" NORMALIZE targets_game)
                        if(targets_engine)
                            set(violation_reason "engine/")
                        elseif(targets_game)
                            set(violation_reason "game/")
                        endif()
                    endforeach()
                endif()
            endif()

            if("${violation_reason}" STREQUAL "" AND forbid_world)
                if(normalized_include MATCHES "^(\\.\\./)*world/")
                    set(violation_reason "world/")
                else()
                    foreach(target_path IN ITEMS "${repo_target}" "${source_relative_target}")
                        cmake_path(IS_PREFIX world_dir "${target_path}" NORMALIZE targets_world)
                        if(targets_world)
                            set(violation_reason "world/")
                        endif()
                    endforeach()
                endif()
            endif()

            if("${violation_reason}" STREQUAL "" AND forbid_rules_internal)
                if(normalized_include MATCHES "^(\\.\\./)*rules/internal/")
                    set(violation_reason "rules/internal/")
                else()
                    foreach(target_path IN ITEMS "${repo_target}" "${source_relative_target}")
                        cmake_path(IS_PREFIX rules_internal_dir "${target_path}" NORMALIZE targets_internal)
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
        "    - rules/ may not include engine/, game/, or world/\n"
        "    - world/ may not include engine/, game/, or rules/internal/\n"
        "    - game/, tools/, and tests/ may not include rules/internal/")
endif()
