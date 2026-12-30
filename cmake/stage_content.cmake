# Stages base content, built-in packs, optional external packs, and
# active_pack.json into STAGED_DIR so native and WebAssembly builds share the
# exact same runtime content layout.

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

if(NOT EXISTS "${SOURCE_CONTENT_DIR}/manifest.json")
    message(FATAL_ERROR
        "stage_content.cmake: missing manifest.json in '${SOURCE_CONTENT_DIR}'.")
endif()

file(MAKE_DIRECTORY "${STAGED_DIR}")
file(REMOVE_RECURSE "${STAGED_DIR}/packs")
file(MAKE_DIRECTORY "${STAGED_DIR}/packs")

file(COPY_FILE
    "${SOURCE_CONTENT_DIR}/manifest.json"
    "${STAGED_DIR}/manifest.json"
    ONLY_IF_DIFFERENT
)
if(EXISTS "${SOURCE_CONTENT_DIR}/fonts")
    file(COPY "${SOURCE_CONTENT_DIR}/fonts" DESTINATION "${STAGED_DIR}")
endif()

if(BUNDLE_ONLY_ACTIVE)
    if(EXISTS "${SOURCE_CONTENT_DIR}/packs/${ACTIVE_PACK}/pack.json")
        file(COPY "${SOURCE_CONTENT_DIR}/packs/${ACTIVE_PACK}"
            DESTINATION "${STAGED_DIR}/packs")
    elseif(NOT "${EXTRA_PACKS_DIR}" STREQUAL "" AND
           EXISTS "${EXTRA_PACKS_DIR}/${ACTIVE_PACK}/pack.json")
        file(COPY "${EXTRA_PACKS_DIR}/${ACTIVE_PACK}"
            DESTINATION "${STAGED_DIR}/packs")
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
        list(SORT builtin_entries)
        foreach(entry IN LISTS builtin_entries)
            if(IS_DIRECTORY "${SOURCE_CONTENT_DIR}/packs/${entry}" AND
               EXISTS "${SOURCE_CONTENT_DIR}/packs/${entry}/pack.json")
                list(APPEND builtin_pack_ids "${entry}")
                file(COPY "${SOURCE_CONTENT_DIR}/packs/${entry}"
                    DESTINATION "${STAGED_DIR}/packs")
            endif()
        endforeach()
    endif()

    if(NOT "${EXTRA_PACKS_DIR}" STREQUAL "")
        if(NOT EXISTS "${EXTRA_PACKS_DIR}" OR NOT IS_DIRECTORY "${EXTRA_PACKS_DIR}")
            message(FATAL_ERROR
                "stage_content.cmake: EXTRA_PACKS_DIR '${EXTRA_PACKS_DIR}' does not exist or is not a directory.")
        endif()
        file(GLOB extra_entries RELATIVE "${EXTRA_PACKS_DIR}" "${EXTRA_PACKS_DIR}/*")
        list(SORT extra_entries)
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
                file(COPY "${candidate}" DESTINATION "${STAGED_DIR}/packs")
            endif()
        endforeach()
    endif()
endif()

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
