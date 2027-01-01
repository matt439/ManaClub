add_library(ManaClubPackLoader STATIC
    pack_loader.cpp
    save_io.cpp
    resume_io.cpp
    resume_io_match.cpp
    resume_io_context.cpp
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

add_library(ManaClubCore STATIC
    audio_manager.cpp
    desktop_prefs.cpp
    pack_assets.cpp
    session_model.cpp
    ui_input.cpp
    ui_theme.cpp
    card_renderer.cpp
    tutorial_script.cpp
    overworld_map.cpp
    duel_vfx.cpp
    duel_layout.cpp
    duel_hud.cpp
    duel_modals.cpp
    duel_target_flow.cpp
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
        labrador_strict_warnings
)

labrador_add_game(ManaClub
    SOURCES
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
        states/duel_state.cpp
    NATIVE_MAIN main.cpp
    WEB_SHELL web/shell.html
    ICON_FILE icons/manaclub.ico
    DPI_MANIFEST dpi_aware.manifest
    WEB_PRELOAD_DIR "${MANACLUB_STAGED_CONTENT_DIR}"
    CONTENT_DEPENDS "${MANACLUB_STAGED_CONTENT_DIR}/.stage.stamp"
    LIBRARIES
        ManaClubCore
        ManaClubPackLoader
        ManaClubWorld
        ManaClubRules
        labrador_strict_warnings
    INCLUDE_DIRS "${CMAKE_SOURCE_DIR}"
    WEB_IDBFS_SAVES
    SMOKE_TEST
    INSTALL_RELEASE
)

if(EMSCRIPTEN)
    # Export _malloc and _free for EM_JS callbacks in platform_transfer.cpp
    # and Labrador's IDBFS save sync (content_root.cpp) under release builds.
    target_link_options(ManaClub PRIVATE
        "-sEXPORTED_FUNCTIONS=_main,_malloc,_free"
    )
endif()

labrador_add_material(ManaClub handheld_lcd SOURCE shaders/handheld_lcd.hlsl)

if(TARGET ManaClub_content)
    add_dependencies(ManaClub_content manaclub_stage_content)
else()
    add_dependencies(ManaClub manaclub_stage_content)
endif()

set(MANACLUB_SW_FILE "${CMAKE_CURRENT_SOURCE_DIR}/web/sw.js")
if(EMSCRIPTEN)
    set(MANACLUB_SW_STAMPED "${CMAKE_CURRENT_BINARY_DIR}/web_stamped/sw.js")
    add_custom_target(ManaClub_stamp_sw
        COMMAND "${CMAKE_COMMAND}"
            "-DSW_INPUT=${CMAKE_CURRENT_SOURCE_DIR}/web/sw.js"
            "-DSW_OUTPUT=${MANACLUB_SW_STAMPED}"
            "-DBUILD_DIR=$<TARGET_FILE_DIR:ManaClub>"
            "-DWEB_DIR=${CMAKE_CURRENT_SOURCE_DIR}/web"
            -P "${CMAKE_SOURCE_DIR}/cmake/stamp_sw.cmake"
        DEPENDS ManaClub
        COMMENT "Stamping sw.js with content-hashed CACHE_NAME"
        VERBATIM
    )
    set(MANACLUB_SW_FILE "${MANACLUB_SW_STAMPED}")
endif()

labrador_bundle_web(ManaClub
    OUTPUT_DIR "${CMAKE_BINARY_DIR}/web-dist/manaclub"
    HAS_PRELOAD_DATA
    EXTRA_FILES
        "manifest.webmanifest=${CMAKE_CURRENT_SOURCE_DIR}/web/manifest.webmanifest"
        "sw.js=${MANACLUB_SW_FILE}"
        "_headers=${CMAKE_CURRENT_SOURCE_DIR}/web/_headers"
        "icon-192.png=${CMAKE_CURRENT_SOURCE_DIR}/web/icons/icon-192.png"
        "icon-512.png=${CMAKE_CURRENT_SOURCE_DIR}/web/icons/icon-512.png"
        "apple-touch-icon.png=${CMAKE_CURRENT_SOURCE_DIR}/web/icons/apple-touch-icon.png"
)

if(TARGET ManaClub_stamp_sw AND TARGET ManaClub_web_dist)
    add_dependencies(ManaClub_web_dist ManaClub_stamp_sw)
endif()
