add_library(ManaClubPackLoader STATIC
    hardened_fs.cpp
    pack_loader.cpp
    pack_loader_cards.cpp
    pack_loader_world.cpp
    pack_loader_campaign.cpp
    save_io.cpp
    resume_io.cpp
    resume_io_match.cpp
    resume_io_context.cpp
    replay_io.cpp
    spire_io.cpp
)
target_include_directories(ManaClubPackLoader PUBLIC
    "${CMAKE_SOURCE_DIR}"
)
target_link_libraries(ManaClubPackLoader
    PUBLIC
        ManaClubWorld
        LabradorEngine
        labrador_settings
    PRIVATE
        labrador_strict_warnings
)
if(MANACLUB_ENABLE_PCH AND NOT MANACLUB_CLANG_TIDY_CMD)
    target_precompile_headers(ManaClubPackLoader PRIVATE
        <algorithm>
        <memory>
        <string>
        <string_view>
        <vector>
        <engine/assets/json.h>
    )
endif()
if(COMMAND manaclub_enable_clang_tidy)
    manaclub_enable_clang_tidy(ManaClubPackLoader)
endif()

if(NOT TARGET lodepng)
    find_package(lodepng CONFIG REQUIRED)
endif()

add_library(ManaClubCore STATIC
    audio_manager.cpp
    desktop_prefs.cpp
    diagnostics_log.cpp
    pack_assets.cpp
    session_model.cpp
    ui_input.cpp
    ui_theme.cpp
    glyph_atlas.cpp
    card_renderer.cpp
    tutorial_script.cpp
    overworld_map.cpp
    zip_import.cpp
    duel_vfx.cpp
    duel_layout.cpp
    duel_hud.cpp
    duel_modals.cpp
    duel_target_flow.cpp
    duel_feedback_observer.cpp
    duel_view_model.cpp
    card_filter_sheet.cpp
    post_duel_routing.cpp
    screen_transition.cpp
)
target_include_directories(ManaClubCore PUBLIC
    "${CMAKE_SOURCE_DIR}"
)
target_link_libraries(ManaClubCore
    PUBLIC
        ManaClubPackLoader
        ManaClubWorld
        ManaClubRules
        LabradorEngine
        labrador_settings
    PRIVATE
        lodepng
        labrador_strict_warnings
)
if(MANACLUB_ENABLE_PCH AND NOT MANACLUB_CLANG_TIDY_CMD)
    target_precompile_headers(ManaClubCore PRIVATE
        <algorithm>
        <memory>
        <string>
        <vector>
        <engine/render/render_resources.h>
        <engine/render/renderer.h>
    )
endif()
if(COMMAND manaclub_enable_clang_tidy)
    manaclub_enable_clang_tidy(ManaClubCore)
endif()

set(MANACLUB_LAZY_BGM_FILES
    "duel_bgm.ogg"
    "boss_bgm.ogg"
    "cup_bgm.ogg"
    "puzzle_bgm.ogg"
    "victory_bgm.ogg"
    "spire_bgm.ogg"
    "duel_tension_stem.ogg"
    "duel_low_life_stem.ogg"
)

if(EMSCRIPTEN)
    set(MANACLUB_WEB_PRELOAD_DIR "${CMAKE_BINARY_DIR}/staged_web_preload")
    set(MANACLUB_WEB_PRELOAD_STAMP "${CMAKE_BINARY_DIR}/staged_web_preload.stamp")
    set(MANACLUB_WEB_PRELOAD_EXEC_STAMP "${CMAKE_BINARY_DIR}/staged_web_preload.exec.stamp")
    set(MANACLUB_STAGE_WEB_SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/stage_web_preload.cmake")
    string(JOIN "," MANACLUB_LAZY_BGM_CSV ${MANACLUB_LAZY_BGM_FILES})

    file(WRITE "${MANACLUB_STAGE_WEB_SCRIPT}" [=[
foreach(req_var SRC_DIR DST_DIR STAMP_FILE EXEC_STAMP_FILE LAZY_BGMS_CSV)
    if(NOT DEFINED ${req_var} OR "${${req_var}}" STREQUAL "")
        message(FATAL_ERROR "stage_web_preload.cmake: ${req_var} must be set.")
    endif()
endforeach()

string(REPLACE "," ";" lazy_bgms "${LAZY_BGMS_CSV}")
file(MAKE_DIRECTORY "${DST_DIR}")

file(GLOB_RECURSE src_files RELATIVE "${SRC_DIR}" LIST_DIRECTORIES false "${SRC_DIR}/*")
set(kept_files "")
foreach(rel IN LISTS src_files)
    if(rel STREQUAL ".stage.stamp")
        continue()
    endif()
    set(skip FALSE)
    if(rel MATCHES "^packs/[^/]+/audio/([^/]+)$")
        set(audio_name "${CMAKE_MATCH_1}")
        list(FIND lazy_bgms "${audio_name}" lazy_idx)
        if(NOT lazy_idx EQUAL -1)
            set(skip TRUE)
        endif()
    endif()
    if(skip)
        continue()
    endif()
    list(APPEND kept_files "${rel}")
    set(src_path "${SRC_DIR}/${rel}")
    set(dst_path "${DST_DIR}/${rel}")
    get_filename_component(parent_dir "${dst_path}" DIRECTORY)
    file(MAKE_DIRECTORY "${parent_dir}")
    file(COPY_FILE "${src_path}" "${dst_path}" ONLY_IF_DIFFERENT)
endforeach()

file(GLOB_RECURSE dst_files RELATIVE "${DST_DIR}" LIST_DIRECTORIES false "${DST_DIR}/*")
foreach(rel IN LISTS dst_files)
    list(FIND kept_files "${rel}" keep_idx)
    if(keep_idx EQUAL -1)
        file(REMOVE "${DST_DIR}/${rel}")
    endif()
endforeach()

file(GLOB_RECURSE dst_dirs RELATIVE "${DST_DIR}" LIST_DIRECTORIES true "${DST_DIR}/*")
if(dst_dirs)
    list(SORT dst_dirs COMPARE STRING CASE SENSITIVE)
    list(REVERSE dst_dirs)
    foreach(rel IN LISTS dst_dirs)
        set(dst_path "${DST_DIR}/${rel}")
        if(IS_DIRECTORY "${dst_path}")
            file(GLOB dir_children "${dst_path}/*")
            list(LENGTH dir_children child_count)
            if(child_count EQUAL 0)
                file(REMOVE_RECURSE "${dst_path}")
            endif()
        endif()
    endforeach()
endif()

list(SORT kept_files COMPARE STRING CASE SENSITIVE)
set(manifest "")
foreach(rel IN LISTS kept_files)
    file(SHA256 "${DST_DIR}/${rel}" h)
    string(APPEND manifest "${rel} ${h}\n")
endforeach()
string(SHA256 digest "${manifest}")
set(stamp_content "${digest}\n")
set(write_stamp TRUE)
if(EXISTS "${STAMP_FILE}")
    file(READ "${STAMP_FILE}" existing_stamp)
    if(existing_stamp STREQUAL stamp_content)
        set(write_stamp FALSE)
    endif()
endif()
if(write_stamp)
    file(WRITE "${STAMP_FILE}" "${stamp_content}")
endif()
# Always update the execution stamp declared as OUTPUT so Ninja marks this step
# clean even when the content-hash stamp is unchanged.
get_filename_component(exec_stamp_dir "${EXEC_STAMP_FILE}" DIRECTORY)
if(exec_stamp_dir)
    file(MAKE_DIRECTORY "${exec_stamp_dir}")
endif()
file(WRITE "${EXEC_STAMP_FILE}" "${stamp_content}")
]=])

    set(manaclub_stage_web_args
        "-DSRC_DIR=${MANACLUB_STAGED_CONTENT_DIR}"
        "-DDST_DIR=${MANACLUB_WEB_PRELOAD_DIR}"
        "-DSTAMP_FILE=${MANACLUB_WEB_PRELOAD_STAMP}"
        "-DEXEC_STAMP_FILE=${MANACLUB_WEB_PRELOAD_EXEC_STAMP}"
        "-DLAZY_BGMS_CSV=${MANACLUB_LAZY_BGM_CSV}"
        -P "${MANACLUB_STAGE_WEB_SCRIPT}"
    )
    execute_process(
        COMMAND "${CMAKE_COMMAND}" ${manaclub_stage_web_args}
        RESULT_VARIABLE manaclub_stage_web_result
    )
    if(NOT manaclub_stage_web_result EQUAL 0)
        message(FATAL_ERROR
            "ManaClub: initial web preload staging failed (exit ${manaclub_stage_web_result}).")
    endif()
    add_custom_command(
        OUTPUT "${MANACLUB_WEB_PRELOAD_EXEC_STAMP}"
        BYPRODUCTS "${MANACLUB_WEB_PRELOAD_STAMP}"
        COMMAND "${CMAKE_COMMAND}" ${manaclub_stage_web_args}
        DEPENDS
            "${MANACLUB_STAGE_WEB_SCRIPT}"
            "${MANACLUB_STAGED_CONTENT_DIR}/.stage.stamp"
        COMMENT "Staging slimmed web preload assets into ${MANACLUB_WEB_PRELOAD_DIR}"
        VERBATIM
    )
    add_custom_target(manaclub_stage_web_preload ALL
        DEPENDS "${MANACLUB_WEB_PRELOAD_EXEC_STAMP}"
    )
    add_dependencies(manaclub_stage_web_preload manaclub_stage_content)
    set(MANACLUB_EFFECTIVE_WEB_PRELOAD_DIR "${MANACLUB_WEB_PRELOAD_DIR}")
    set(MANACLUB_EFFECTIVE_CONTENT_DEPENDS "${MANACLUB_WEB_PRELOAD_STAMP}")
else()
    set(MANACLUB_EFFECTIVE_WEB_PRELOAD_DIR "${MANACLUB_STAGED_CONTENT_DIR}")
    set(MANACLUB_EFFECTIVE_CONTENT_DEPENDS "${MANACLUB_STAGED_CONTENT_DIR}/.stage.stamp")
endif()

add_library(ManaClubStates STATIC
    platform_transfer.cpp
    post_fx.cpp
    game_session.cpp
    states/title_state.cpp
    states/pack_select_state.cpp
    states/starter_picker_state.cpp
    states/club_hall_state.cpp
    states/club_overworld_state.cpp
    states/shop_state.cpp
    states/booster_open_state.cpp
    states/deck_builder_state.cpp
    states/settings_state.cpp
    states/victory_state.cpp
    states/card_gallery_state.cpp
    states/tournament_state.cpp
    states/limited_state.cpp
    states/puzzle_state.cpp
    states/profile_state.cpp
    states/bounty_board_state.cpp
    states/skirmish_state.cpp
    states/replay_state.cpp
    states/spire_state.cpp
    states/duel_state.cpp
)
target_include_directories(ManaClubStates PUBLIC
    "${CMAKE_SOURCE_DIR}"
)
target_link_libraries(ManaClubStates
    PUBLIC
        ManaClubCore
        ManaClubPackLoader
        ManaClubWorld
        ManaClubRules
        LabradorEngine
        labrador_settings
    PRIVATE
        labrador_strict_warnings
)
if(MANACLUB_ENABLE_PCH AND NOT MANACLUB_CLANG_TIDY_CMD)
    target_precompile_headers(ManaClubStates PRIVATE
        <algorithm>
        <memory>
        <string>
        <vector>
        <engine/render/render_resources.h>
        <engine/render/renderer.h>
    )
endif()
if(COMMAND manaclub_enable_clang_tidy)
    manaclub_enable_clang_tidy(ManaClubStates)
endif()
if(WIN32 AND NOT EMSCRIPTEN)
    target_link_libraries(ManaClubStates PRIVATE comdlg32)
elseif(NOT WIN32 AND NOT EMSCRIPTEN)
    # Explicitly link SDL3::SDL3 when an SDL3 backend is active on POSIX
    # because platform_transfer.cpp uses SDL3 clipboard APIs and LabradorEngine
    # links SDL3::SDL3 PRIVATE.
    if(LABRADOR_AUDIO_BACKEND STREQUAL "sdl3" OR
       LABRADOR_INPUT_BACKEND STREQUAL "sdl3" OR
       LABRADOR_WINDOW_BACKEND STREQUAL "sdl3")
        if(NOT TARGET SDL3::SDL3)
            if(COMMAND labrador_find_package)
                labrador_find_package(SDL3 PORT sdl3)
            else()
                find_package(SDL3 CONFIG REQUIRED)
            endif()
        endif()
        target_link_libraries(ManaClubStates PRIVATE SDL3::SDL3)
        target_compile_definitions(ManaClubStates PRIVATE MANACLUB_HAS_SDL3_CLIPBOARD=1)
    endif()
endif()
labrador_add_material(ManaClubStates handheld_lcd SOURCE shaders/handheld_lcd.hlsl)

labrador_add_game(ManaClub
    SOURCES
        golden_capture.cpp
    NATIVE_MAIN main.cpp
    WEB_SHELL web/shell.html
    ICON_FILE icons/manaclub.ico
    DPI_MANIFEST dpi_aware.manifest
    WEB_PRELOAD_DIR "${MANACLUB_EFFECTIVE_WEB_PRELOAD_DIR}"
    CONTENT_DEPENDS "${MANACLUB_EFFECTIVE_CONTENT_DEPENDS}"
    LIBRARIES
        ManaClubStates
        labrador_strict_warnings
    INCLUDE_DIRS "${CMAKE_SOURCE_DIR}"
    WEB_IDBFS_SAVES
    SMOKE_TEST
    INSTALL_RELEASE
)
if(MANACLUB_ENABLE_PCH AND NOT MANACLUB_CLANG_TIDY_CMD)
    target_precompile_headers(ManaClub PRIVATE
        <algorithm>
        <memory>
        <string>
        <vector>
        <engine/render/render_resources.h>
        <engine/render/renderer.h>
    )
endif()
if(COMMAND manaclub_enable_clang_tidy)
    manaclub_enable_clang_tidy(ManaClub)
endif()

if(EMSCRIPTEN)
    # Export _malloc and _free for EM_JS callbacks in platform_transfer.cpp
    # and Labrador's IDBFS save sync (content_root.cpp) under release builds.
    # Use -Oz and -flto (applied to all targets in root CMakeLists.txt), plus
    # -Oz, -sMALLOC=emmalloc, -sLZ4=1, -sNO_EXIT_RUNTIME=1, -sSUPPORT_LONGJMP=0,
    # and -sEVAL_CTORS=2 at link time for Release size wins;
    # avoid --closure 1 because Module.labradorAudio, FS.syncfs, and
    # window.ManaClubBridge are shared across shell.js, JS libraries, and EM_JS hooks.
    target_link_options(ManaClub PRIVATE
        "-sEXPORTED_FUNCTIONS=_main,_malloc,_free,_manaclub_set_focus_muted"
        "$<$<CONFIG:Release>:-Oz>"
        "$<$<CONFIG:Release>:-sMALLOC=emmalloc>"
        "$<$<CONFIG:Release>:-sLZ4=1>"
        "$<$<CONFIG:Release>:-sNO_EXIT_RUNTIME=1>"
        "$<$<CONFIG:Release>:-sSUPPORT_LONGJMP=0>"
        "$<$<CONFIG:Release>:-sEVAL_CTORS=2>"
    )
else()
    install(FILES "${CMAKE_SOURCE_DIR}/LICENSE"
        DESTINATION .)
    if(APPLE)
        set(MANACLUB_INFO_PLIST "${CMAKE_CURRENT_BINARY_DIR}/Info.plist")
        file(WRITE "${MANACLUB_INFO_PLIST}"
"<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
"<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
"<plist version=\"1.0\">\n"
"<dict>\n"
"    <key>CFBundleDevelopmentRegion</key>\n"
"    <string>en</string>\n"
"    <key>CFBundleDisplayName</key>\n"
"    <string>ManaClub</string>\n"
"    <key>CFBundleExecutable</key>\n"
"    <string>ManaClub</string>\n"
"    <key>CFBundleIdentifier</key>\n"
"    <string>com.manaclub.game</string>\n"
"    <key>CFBundleInfoDictionaryVersion</key>\n"
"    <string>6.0</string>\n"
"    <key>CFBundleName</key>\n"
"    <string>ManaClub</string>\n"
"    <key>CFBundlePackageType</key>\n"
"    <string>APPL</string>\n"
"    <key>CFBundleShortVersionString</key>\n"
"    <string>${PROJECT_VERSION}</string>\n"
"    <key>CFBundleVersion</key>\n"
"    <string>${PROJECT_VERSION}</string>\n"
"    <key>LSMinimumSystemVersion</key>\n"
"    <string>11.0</string>\n"
"    <key>NSHighResolutionCapable</key>\n"
"    <true/>\n"
"</dict>\n"
"</plist>\n")
        # Keep ManaClub as a flat non-bundle executable on macOS so it matches
        # labrador_add_game(... INSTALL_RELEASE)'s RUNTIME DESTINATION . layout
        # and content_root.cpp's executable_directory() lookup.
        set_target_properties(ManaClub PROPERTIES
            MACOSX_BUNDLE FALSE
        )
        install(FILES "${MANACLUB_INFO_PLIST}"
            DESTINATION share/manaclub
            RENAME Info.plist)
        install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/web/icons/icon-512.png"
            DESTINATION share/manaclub
            RENAME icon-512.png)
    elseif(UNIX)
        set(MANACLUB_DESKTOP_FILE "${CMAKE_CURRENT_BINARY_DIR}/manaclub.desktop")
        file(WRITE "${MANACLUB_DESKTOP_FILE}"
"[Desktop Entry]\n"
"Type=Application\n"
"Name=ManaClub\n"
"Comment=Offline-first portrait trading card club RPG\n"
"Exec=./ManaClub\n"
"Icon=manaclub\n"
"Terminal=false\n"
"Categories=Game;CardGame;\n"
"StartupWMClass=ManaClub\n")
        install(FILES "${MANACLUB_DESKTOP_FILE}"
            DESTINATION share/applications)
        install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/web/icons/icon-512.png"
            DESTINATION share/icons/hicolor/512x512/apps
            RENAME manaclub.png)
    endif()
endif()

if(NOT EMSCRIPTEN AND TARGET ManaClub)
    target_link_libraries(ManaClub PRIVATE lodepng)
endif()

if(TARGET ManaClub_content)
    add_dependencies(ManaClub_content manaclub_stage_content)
else()
    add_dependencies(ManaClub manaclub_stage_content)
    if(TARGET manaclub_stage_web_preload)
        add_dependencies(ManaClub manaclub_stage_web_preload)
    endif()
endif()

set(MANACLUB_SHELL_JS_FILES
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
string(JOIN "," MANACLUB_SHELL_JS_CSV ${MANACLUB_SHELL_JS_FILES})
set(MANACLUB_SHELL_JS_PATHS "")
foreach(shell_js IN LISTS MANACLUB_SHELL_JS_FILES)
    list(APPEND MANACLUB_SHELL_JS_PATHS "${CMAKE_CURRENT_SOURCE_DIR}/web/${shell_js}")
endforeach()

set(MANACLUB_SW_FILE "${CMAKE_CURRENT_SOURCE_DIR}/web/sw.js")
if(EMSCRIPTEN)
    set(MANACLUB_SW_STAMPED "${CMAKE_CURRENT_BINARY_DIR}/web_stamped/sw.js")
    set(MANACLUB_LAZY_BGM_DIR
        "${MANACLUB_STAGED_CONTENT_DIR}/packs/${MANACLUB_ACTIVE_PACK}/audio")
    add_custom_target(ManaClub_stamp_sw
        COMMAND "${CMAKE_COMMAND}"
            "-DSW_INPUT=${CMAKE_CURRENT_SOURCE_DIR}/web/sw.js"
            "-DSW_OUTPUT=${MANACLUB_SW_STAMPED}"
            "-DBUILD_DIR=$<TARGET_FILE_DIR:ManaClub>"
            "-DWEB_DIR=${CMAKE_CURRENT_SOURCE_DIR}/web"
            "-DSHELL_JS_FILES=${MANACLUB_SHELL_JS_CSV}"
            "-DLAZY_BGM_DIR=${MANACLUB_LAZY_BGM_DIR}"
            "-DLAZY_BGM_FILES=${MANACLUB_LAZY_BGM_CSV}"
            -P "${CMAKE_SOURCE_DIR}/cmake/stamp_sw.cmake"
        DEPENDS
            ManaClub
            "${CMAKE_CURRENT_SOURCE_DIR}/web/sw.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/web/shell.css"
            "${CMAKE_SOURCE_DIR}/cmake/stamp_sw.cmake"
            ${MANACLUB_SHELL_JS_PATHS}
        COMMENT "Stamping sw.js with content-hashed CACHE_NAME"
        VERBATIM
    )
    add_dependencies(ManaClub_stamp_sw ManaClub manaclub_stage_content)
    set(MANACLUB_SW_FILE "${MANACLUB_SW_STAMPED}")
endif()

set(MANACLUB_WEB_EXTRA_FILES
    "shell.css=${CMAKE_CURRENT_SOURCE_DIR}/web/shell.css"
)
foreach(shell_js IN LISTS MANACLUB_SHELL_JS_FILES)
    list(APPEND MANACLUB_WEB_EXTRA_FILES "${shell_js}=${CMAKE_CURRENT_SOURCE_DIR}/web/${shell_js}")
endforeach()
list(APPEND MANACLUB_WEB_EXTRA_FILES
    "manifest.webmanifest=${CMAKE_CURRENT_SOURCE_DIR}/web/manifest.webmanifest"
    "sw.js=${MANACLUB_SW_FILE}"
    "_headers=${CMAKE_CURRENT_SOURCE_DIR}/web/_headers"
    "icon-192.png=${CMAKE_CURRENT_SOURCE_DIR}/web/icons/icon-192.png"
    "icon-512.png=${CMAKE_CURRENT_SOURCE_DIR}/web/icons/icon-512.png"
    "apple-touch-icon.png=${CMAKE_CURRENT_SOURCE_DIR}/web/icons/apple-touch-icon.png"
)
if(EMSCRIPTEN)
    foreach(lazy_bgm IN LISTS MANACLUB_LAZY_BGM_FILES)
        set(lazy_bgm_src
            "${MANACLUB_STAGED_CONTENT_DIR}/packs/${MANACLUB_ACTIVE_PACK}/audio/${lazy_bgm}")
        if(EXISTS "${lazy_bgm_src}")
            list(APPEND MANACLUB_WEB_EXTRA_FILES "${lazy_bgm}=${lazy_bgm_src}")
        endif()
    endforeach()
endif()

labrador_bundle_web(ManaClub
    OUTPUT_DIR "${CMAKE_BINARY_DIR}/web-dist/manaclub"
    BUNDLE_TARGET ManaClub_web_bundle
    HAS_PRELOAD_DATA
    EXTRA_FILES
        ${MANACLUB_WEB_EXTRA_FILES}
    EXTRA_LICENCES
        "ManaClub=${CMAKE_SOURCE_DIR}/LICENSE"
        "KaTeX_Typewriter-Regular=${CMAKE_SOURCE_DIR}/content/fonts/OFL-katex.txt"
)

if(TARGET ManaClub_stamp_sw AND TARGET ManaClub_web_bundle)
    add_dependencies(ManaClub_web_bundle ManaClub_stamp_sw)
endif()

if(EMSCRIPTEN)
    set(MANACLUB_STUDIO_WEB_FILES
        "index.html"
        "studio.css"
        "studio.js"
        "studio_worker.js"
        "studio_zip.js"
    )
    set(MANACLUB_STUDIO_DIST_DIR "${CMAKE_BINARY_DIR}/web-dist/manaclub/studio")
    set(manaclub_studio_copy_cmds "")
    foreach(studio_file IN LISTS MANACLUB_STUDIO_WEB_FILES)
        list(APPEND manaclub_studio_copy_cmds
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${CMAKE_CURRENT_SOURCE_DIR}/web/studio/${studio_file}"
                "${MANACLUB_STUDIO_DIST_DIR}/${studio_file}"
        )
    endforeach()
    # Run AFTER ManaClub_web_bundle because bundle.mjs wipes OUTPUT_DIR before
    # populating root player PWA files and BUILD.json.
    add_custom_target(ManaClub_stage_studio
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${MANACLUB_STUDIO_DIST_DIR}"
        ${manaclub_studio_copy_cmds}
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE_DIR:ManaClubStudioCore>/ManaClubStudioCore.js"
            "${MANACLUB_STUDIO_DIST_DIR}/ManaClubStudioCore.js"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "$<TARGET_FILE_DIR:ManaClubStudioCore>/ManaClubStudioCore.wasm"
            "${MANACLUB_STUDIO_DIST_DIR}/ManaClubStudioCore.wasm"
        COMMENT "Staging Browser Pack Studio into ${MANACLUB_STUDIO_DIST_DIR}"
        VERBATIM
    )
    if(TARGET ManaClub_web_bundle)
        add_dependencies(ManaClub_stage_studio ManaClub_web_bundle)
    endif()
    # ManaClubStudioCore is declared in root CMakeLists.txt after add_subdirectory(game),
    # so defer wiring this target dependency until the end of root configure.
    cmake_language(DEFER DIRECTORY "${CMAKE_SOURCE_DIR}" CALL
        add_dependencies ManaClub_stage_studio ManaClubStudioCore)
    add_custom_target(ManaClub_web_dist
        DEPENDS ManaClub_stage_studio
    )
endif()
