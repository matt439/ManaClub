# Stamps game/web/sw.js with a deterministic content hash over all precached
# web release artifacts, any staged lazy BGM .ogg tracks, and sw.js itself so
# every asset or worker update produces a distinct CACHE_NAME and triggers
# atomic Service Worker updates.

foreach(_var IN ITEMS SW_INPUT SW_OUTPUT BUILD_DIR WEB_DIR)
    if(NOT DEFINED ${_var} OR "${${_var}}" STREQUAL "")
        message(FATAL_ERROR "stamp_sw.cmake: required variable ${_var} is missing.")
    endif()
endforeach()

if(DEFINED ENV{SOURCE_DATE_EPOCH} AND NOT "$ENV{SOURCE_DATE_EPOCH}" STREQUAL "")
    if(NOT "$ENV{SOURCE_DATE_EPOCH}" MATCHES "^[0-9]+$")
        message(FATAL_ERROR
            "stamp_sw.cmake: SOURCE_DATE_EPOCH must be a non-negative integer, "
            "got '$ENV{SOURCE_DATE_EPOCH}'.")
    endif()
    message(STATUS
        "stamp_sw.cmake: SOURCE_DATE_EPOCH=$ENV{SOURCE_DATE_EPOCH} (deterministic stamping active)")
endif()

set(_default_shell_js_files
    "shell.js"
    "shell_app.js"
    "shell_dom.js"
    "shell_idbfs.js"
    "shell_audio.js"
    "shell_overlays.js"
    "shell_bridge.js"
    "shell_zip.js"
    "shell_sw.js"
)
if(DEFINED SHELL_JS_FILES AND NOT "${SHELL_JS_FILES}" STREQUAL "")
    string(REPLACE "," ";" _shell_js_list "${SHELL_JS_FILES}")
else()
    set(_shell_js_list ${_default_shell_js_files})
endif()
list(REMOVE_DUPLICATES _shell_js_list)
list(SORT _shell_js_list COMPARE STRING CASE SENSITIVE)

set(_hash_entries
    "sw.js|${SW_INPUT}"
    "index.html|${BUILD_DIR}/ManaClub.html"
    "shell.css|${WEB_DIR}/shell.css"
    "ManaClub.js|${BUILD_DIR}/ManaClub.js"
    "ManaClub.wasm|${BUILD_DIR}/ManaClub.wasm"
    "ManaClub.data|${BUILD_DIR}/ManaClub.data"
    "manifest.webmanifest|${WEB_DIR}/manifest.webmanifest"
    "icon-192.png|${WEB_DIR}/icons/icon-192.png"
    "icon-512.png|${WEB_DIR}/icons/icon-512.png"
    "apple-touch-icon.png|${WEB_DIR}/icons/apple-touch-icon.png"
)
foreach(_js IN LISTS _shell_js_list)
    if(NOT "${_js}" STREQUAL "")
        list(APPEND _hash_entries "${_js}|${WEB_DIR}/${_js}")
    endif()
endforeach()

set(_lazy_bgm_present "")
if(DEFINED LAZY_BGM_DIR AND NOT "${LAZY_BGM_DIR}" STREQUAL "" AND
   DEFINED LAZY_BGM_FILES AND NOT "${LAZY_BGM_FILES}" STREQUAL "")
    string(REPLACE "," ";" _lazy_bgm_list "${LAZY_BGM_FILES}")
    foreach(_bgm IN LISTS _lazy_bgm_list)
        if(NOT "${_bgm}" STREQUAL "" AND EXISTS "${LAZY_BGM_DIR}/${_bgm}")
            list(APPEND _hash_entries "${_bgm}|${LAZY_BGM_DIR}/${_bgm}")
            list(APPEND _lazy_bgm_present "${_bgm}")
        endif()
    endforeach()
endif()
list(REMOVE_DUPLICATES _lazy_bgm_present)
list(SORT _lazy_bgm_present COMPARE STRING CASE SENSITIVE)
list(SORT _hash_entries COMPARE STRING CASE SENSITIVE)

set(_combined "")
foreach(_entry IN LISTS _hash_entries)
    string(REPLACE "|" ";" _pair "${_entry}")
    list(GET _pair 0 _label)
    list(GET _pair 1 _f)
    if(NOT EXISTS "${_f}")
        message(FATAL_ERROR "stamp_sw.cmake: missing input file '${_f}'.")
    endif()
    file(SHA256 "${_f}" _fhash)
    string(APPEND _combined "${_label} ${_fhash}\n")
endforeach()

string(SHA256 _full_hash "${_combined}")
string(SUBSTRING "${_full_hash}" 0 12 _short_hash)

file(READ "${SW_INPUT}" _sw_content)
set(_marker "const CACHE_NAME = CACHE_PREFIX + \"v1\";")
string(FIND "${_sw_content}" "${_marker}" _pos)
if(_pos EQUAL -1)
    message(FATAL_ERROR "stamp_sw.cmake: CACHE_NAME marker not found in '${SW_INPUT}'.")
endif()

string(REPLACE "${_marker}" "const CACHE_NAME = CACHE_PREFIX + \"${_short_hash}\";" _stamped "${_sw_content}")

set(_audio_marker "const OPTIONAL_AUDIO_URLS = /*__MANACLUB_OPTIONAL_AUDIO_URLS__*/ [];")
string(FIND "${_stamped}" "${_audio_marker}" _audio_pos)
if(_audio_pos EQUAL -1)
    message(FATAL_ERROR "stamp_sw.cmake: OPTIONAL_AUDIO_URLS marker not found in '${SW_INPUT}'.")
endif()

if(_lazy_bgm_present)
    set(_audio_items "")
    foreach(_bgm IN LISTS _lazy_bgm_present)
        list(APPEND _audio_items "  \"./${_bgm}\"")
    endforeach()
    string(JOIN ",\n" _audio_items_joined ${_audio_items})
    set(_optional_audio_decl "const OPTIONAL_AUDIO_URLS = [\n${_audio_items_joined}\n];")
else()
    set(_optional_audio_decl "const OPTIONAL_AUDIO_URLS = [];")
endif()
string(REPLACE "${_audio_marker}" "${_optional_audio_decl}" _stamped "${_stamped}")

get_filename_component(_out_dir "${SW_OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${_out_dir}")
set(_write_sw TRUE)
if(EXISTS "${SW_OUTPUT}")
    file(READ "${SW_OUTPUT}" _existing_sw)
    if(_existing_sw STREQUAL _stamped)
        set(_write_sw FALSE)
    endif()
endif()
if(_write_sw)
    file(WRITE "${SW_OUTPUT}" "${_stamped}")
endif()
message(STATUS "Stamped sw.js with CACHE_NAME manaclub-pwa-${_short_hash}")
