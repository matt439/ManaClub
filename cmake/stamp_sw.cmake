# Stamps game/web/sw.js with a deterministic content hash over all precached
# web release artifacts and sw.js itself so every asset or worker update
# produces a distinct CACHE_NAME and triggers atomic Service Worker updates.

foreach(_var IN ITEMS SW_INPUT SW_OUTPUT BUILD_DIR WEB_DIR)
    if(NOT DEFINED ${_var} OR "${${_var}}" STREQUAL "")
        message(FATAL_ERROR "stamp_sw.cmake: required variable ${_var} is missing.")
    endif()
endforeach()

set(_hash_files
    "${SW_INPUT}"
    "${BUILD_DIR}/ManaClub.html"
    "${WEB_DIR}/shell.css"
    "${WEB_DIR}/shell.js"
    "${BUILD_DIR}/ManaClub.js"
    "${BUILD_DIR}/ManaClub.wasm"
    "${BUILD_DIR}/ManaClub.data"
    "${WEB_DIR}/manifest.webmanifest"
    "${WEB_DIR}/icons/icon-192.png"
    "${WEB_DIR}/icons/icon-512.png"
    "${WEB_DIR}/icons/apple-touch-icon.png"
)

set(_combined "")
foreach(_f IN LISTS _hash_files)
    if(NOT EXISTS "${_f}")
        message(FATAL_ERROR "stamp_sw.cmake: missing input file '${_f}'.")
    endif()
    file(SHA256 "${_f}" _fhash)
    string(APPEND _combined "${_fhash}\n")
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

get_filename_component(_out_dir "${SW_OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${_out_dir}")
file(WRITE "${SW_OUTPUT}" "${_stamped}")
message(STATUS "Stamped sw.js with CACHE_NAME manaclub-pwa-${_short_hash}")
