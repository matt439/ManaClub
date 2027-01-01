# Stages base content, built-in packs, optional external packs, and
# active_pack.json into STAGED_DIR so native and WebAssembly builds share the
# exact same runtime content layout. Uses incremental content-checked copies
# and writes STAGED_DIR/.stage.stamp only when staged contents or file lists
# change, so downstream Emscripten LINK_DEPENDS rebuilds stay exact and fast.
# When EXEC_STAMP_FILE is provided (outside STAGED_DIR), it is rewritten
# unconditionally on every run so Ninja marks the custom command clean even when
# .stage.stamp is unchanged.

foreach(required_var SOURCE_CONTENT_DIR ACTIVE_PACK STAGED_DIR)
    if(NOT DEFINED ${required_var} OR "${${required_var}}" STREQUAL "")
        message(FATAL_ERROR "stage_content.cmake: ${required_var} must be set.")
    endif()
endforeach()

if(NOT DEFINED EXTRA_PACKS_DIR)
    set(EXTRA_PACKS_DIR "")
endif()
if(NOT DEFINED BUNDLE_ONLY_ACTIVE)
    set(BUNDLE_ONLY_ACTIVE OFF)
endif()

if(DEFINED ENV{SOURCE_DATE_EPOCH} AND NOT "$ENV{SOURCE_DATE_EPOCH}" STREQUAL "")
    if(NOT "$ENV{SOURCE_DATE_EPOCH}" MATCHES "^[0-9]+$")
        message(FATAL_ERROR
            "stage_content.cmake: SOURCE_DATE_EPOCH must be a non-negative integer, "
            "got '$ENV{SOURCE_DATE_EPOCH}'.")
    endif()
    message(STATUS
        "stage_content.cmake: SOURCE_DATE_EPOCH=$ENV{SOURCE_DATE_EPOCH} (deterministic staging active)")
endif()

if(NOT EXISTS "${SOURCE_CONTENT_DIR}/manifest.json")
    message(FATAL_ERROR
        "stage_content.cmake: missing manifest.json in '${SOURCE_CONTENT_DIR}'.")
endif()

function(manaclub_sync_directory src_dir dst_dir)
    if(EXISTS "${dst_dir}" AND NOT IS_DIRECTORY "${dst_dir}")
        file(REMOVE "${dst_dir}")
    endif()
    file(MAKE_DIRECTORY "${dst_dir}")

    file(GLOB_RECURSE src_files RELATIVE "${src_dir}" LIST_DIRECTORIES false
        "${src_dir}/*")
    list(SORT src_files COMPARE STRING CASE SENSITIVE)
    foreach(rel IN LISTS src_files)
        set(src_path "${src_dir}/${rel}")
        set(dst_path "${dst_dir}/${rel}")
        get_filename_component(parent_dir "${dst_path}" DIRECTORY)
        if(EXISTS "${parent_dir}" AND NOT IS_DIRECTORY "${parent_dir}")
            file(REMOVE "${parent_dir}")
        endif()
        file(MAKE_DIRECTORY "${parent_dir}")
        if(EXISTS "${dst_path}" AND IS_DIRECTORY "${dst_path}")
            file(REMOVE_RECURSE "${dst_path}")
        endif()
        file(COPY_FILE "${src_path}" "${dst_path}" ONLY_IF_DIFFERENT)
    endforeach()

    file(GLOB_RECURSE dst_files RELATIVE "${dst_dir}" LIST_DIRECTORIES false
        "${dst_dir}/*")
    list(SORT dst_files COMPARE STRING CASE SENSITIVE)
    foreach(rel IN LISTS dst_files)
        list(FIND src_files "${rel}" found_index)
        if(found_index EQUAL -1)
            file(REMOVE "${dst_dir}/${rel}")
        endif()
    endforeach()

    file(GLOB_RECURSE dst_dirs RELATIVE "${dst_dir}" LIST_DIRECTORIES true
        "${dst_dir}/*")
    if(dst_dirs)
        list(SORT dst_dirs COMPARE STRING CASE SENSITIVE)
        list(REVERSE dst_dirs)
        foreach(rel IN LISTS dst_dirs)
            set(dst_path "${dst_dir}/${rel}")
            if(IS_DIRECTORY "${dst_path}")
                file(GLOB dir_children "${dst_path}/*")
                list(LENGTH dir_children child_count)
                if(child_count EQUAL 0)
                    file(REMOVE_RECURSE "${dst_path}")
                endif()
            endif()
        endforeach()
    endif()
endfunction()

file(MAKE_DIRECTORY "${STAGED_DIR}")
if(EXISTS "${STAGED_DIR}/packs" AND NOT IS_DIRECTORY "${STAGED_DIR}/packs")
    file(REMOVE "${STAGED_DIR}/packs")
endif()
file(MAKE_DIRECTORY "${STAGED_DIR}/packs")

file(COPY_FILE
    "${SOURCE_CONTENT_DIR}/manifest.json"
    "${STAGED_DIR}/manifest.json"
    ONLY_IF_DIFFERENT
)

if(EXISTS "${SOURCE_CONTENT_DIR}/fonts" AND IS_DIRECTORY "${SOURCE_CONTENT_DIR}/fonts")
    manaclub_sync_directory("${SOURCE_CONTENT_DIR}/fonts" "${STAGED_DIR}/fonts")
elseif(EXISTS "${STAGED_DIR}/fonts")
    file(REMOVE_RECURSE "${STAGED_DIR}/fonts")
endif()

set(desired_pack_ids "")
set(desired_pack_sources "")

if(BUNDLE_ONLY_ACTIVE)
    if(EXISTS "${SOURCE_CONTENT_DIR}/packs/${ACTIVE_PACK}/pack.json")
        list(APPEND desired_pack_ids "${ACTIVE_PACK}")
        list(APPEND desired_pack_sources "${SOURCE_CONTENT_DIR}/packs/${ACTIVE_PACK}")
    elseif(NOT "${EXTRA_PACKS_DIR}" STREQUAL "" AND
           EXISTS "${EXTRA_PACKS_DIR}/${ACTIVE_PACK}/pack.json")
        list(APPEND desired_pack_ids "${ACTIVE_PACK}")
        list(APPEND desired_pack_sources "${EXTRA_PACKS_DIR}/${ACTIVE_PACK}")
    else()
        message(FATAL_ERROR
            "stage_content.cmake: active pack '${ACTIVE_PACK}' not found in "
            "'${SOURCE_CONTENT_DIR}/packs' or EXTRA_PACKS_DIR ('${EXTRA_PACKS_DIR}').")
    endif()
else()
    set(builtin_pack_ids "")
    if(EXISTS "${SOURCE_CONTENT_DIR}/packs")
        file(GLOB builtin_entries RELATIVE "${SOURCE_CONTENT_DIR}/packs"
            "${SOURCE_CONTENT_DIR}/packs/*")
        list(SORT builtin_entries COMPARE STRING CASE SENSITIVE)
        foreach(entry IN LISTS builtin_entries)
            if(IS_DIRECTORY "${SOURCE_CONTENT_DIR}/packs/${entry}" AND
               EXISTS "${SOURCE_CONTENT_DIR}/packs/${entry}/pack.json")
                list(APPEND builtin_pack_ids "${entry}")
                list(APPEND desired_pack_ids "${entry}")
                list(APPEND desired_pack_sources "${SOURCE_CONTENT_DIR}/packs/${entry}")
            endif()
        endforeach()
    endif()

    if(NOT "${EXTRA_PACKS_DIR}" STREQUAL "")
        if(NOT EXISTS "${EXTRA_PACKS_DIR}" OR NOT IS_DIRECTORY "${EXTRA_PACKS_DIR}")
            message(FATAL_ERROR
                "stage_content.cmake: EXTRA_PACKS_DIR '${EXTRA_PACKS_DIR}' does not exist or is not a directory.")
        endif()
        file(GLOB extra_entries RELATIVE "${EXTRA_PACKS_DIR}" "${EXTRA_PACKS_DIR}/*")
        list(SORT extra_entries COMPARE STRING CASE SENSITIVE)
        foreach(entry IN LISTS extra_entries)
            if(entry MATCHES "^\\.")
                continue()
            endif()
            set(candidate "${EXTRA_PACKS_DIR}/${entry}")
            if(IS_DIRECTORY "${candidate}" AND EXISTS "${candidate}/pack.json")
                list(FIND builtin_pack_ids "${entry}" collision_index)
                if(NOT collision_index EQUAL -1)
                    message(FATAL_ERROR
                        "stage_content.cmake: external pack '${entry}' collides with built-in pack id.")
                endif()
                list(APPEND desired_pack_ids "${entry}")
                list(APPEND desired_pack_sources "${candidate}")
            endif()
        endforeach()
    endif()
endif()

# Incrementally sync each desired pack directory, then prune removed packs.
list(LENGTH desired_pack_ids pack_count)
if(pack_count GREATER 0)
    math(EXPR last_pack_index "${pack_count} - 1")
    foreach(i RANGE 0 ${last_pack_index})
        list(GET desired_pack_ids ${i} pack_id)
        list(GET desired_pack_sources ${i} pack_src)
        manaclub_sync_directory("${pack_src}" "${STAGED_DIR}/packs/${pack_id}")
    endforeach()
endif()

file(GLOB staged_pack_entries RELATIVE "${STAGED_DIR}/packs"
    "${STAGED_DIR}/packs/*")
list(SORT staged_pack_entries COMPARE STRING CASE SENSITIVE)
foreach(entry IN LISTS staged_pack_entries)
    list(FIND desired_pack_ids "${entry}" keep_index)
    if(keep_index EQUAL -1)
        file(REMOVE_RECURSE "${STAGED_DIR}/packs/${entry}")
    endif()
endforeach()

if(NOT EXISTS "${STAGED_DIR}/packs/${ACTIVE_PACK}/pack.json")
    message(FATAL_ERROR
        "stage_content.cmake: active pack '${ACTIVE_PACK}' was not staged "
        "(expected '${STAGED_DIR}/packs/${ACTIVE_PACK}/pack.json').")
endif()

set(active_pack_json "{\n  \"active_pack\": \"${ACTIVE_PACK}\"\n}\n")
set(active_pack_file "${STAGED_DIR}/active_pack.json")
set(write_active TRUE)
if(EXISTS "${active_pack_file}")
    file(READ "${active_pack_file}" existing_active_json)
    if(existing_active_json STREQUAL active_pack_json)
        set(write_active FALSE)
    endif()
endif()
if(write_active)
    file(WRITE "${active_pack_file}" "${active_pack_json}")
endif()

# Compute deterministic manifest hash over all staged files (excluding the stamp)
# and rewrite .stage.stamp only when staged hashes or file lists change.
set(stamp_file "${STAGED_DIR}/.stage.stamp")
file(GLOB_RECURSE staged_files RELATIVE "${STAGED_DIR}" LIST_DIRECTORIES false
    "${STAGED_DIR}/*")
list(REMOVE_ITEM staged_files ".stage.stamp")
list(SORT staged_files COMPARE STRING CASE SENSITIVE)
set(stamp_manifest "")
foreach(rel IN LISTS staged_files)
    file(SHA256 "${STAGED_DIR}/${rel}" file_hash)
    string(APPEND stamp_manifest "${rel} ${file_hash}\n")
endforeach()
string(SHA256 stamp_hash "${stamp_manifest}")
set(stamp_content "${stamp_hash}\n")

set(write_stamp TRUE)
if(EXISTS "${stamp_file}")
    file(READ "${stamp_file}" existing_stamp)
    if(existing_stamp STREQUAL stamp_content)
        set(write_stamp FALSE)
    endif()
endif()
if(write_stamp)
    file(WRITE "${stamp_file}" "${stamp_content}")
endif()
if(DEFINED EXEC_STAMP_FILE AND NOT "${EXEC_STAMP_FILE}" STREQUAL "")
    get_filename_component(exec_stamp_dir "${EXEC_STAMP_FILE}" DIRECTORY)
    if(exec_stamp_dir)
        file(MAKE_DIRECTORY "${exec_stamp_dir}")
    endif()
    file(WRITE "${EXEC_STAMP_FILE}" "${stamp_content}")
endif()
