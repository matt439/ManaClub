add_library(ManaClubPackLoader STATIC
    pack_loader.cpp
    save_io.cpp
    resume_io.cpp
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
    pack_assets.cpp
    ui_theme.cpp
    card_renderer.cpp
    tutorial_script.cpp
    overworld_map.cpp
    duel_vfx.cpp
    duel_layout.cpp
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
        states/duel_state.cpp
    NATIVE_MAIN main.cpp
    WEB_SHELL web/shell.html
    DPI_MANIFEST dpi_aware.manifest
    WEB_PRELOAD_DIR "${MANACLUB_STAGED_CONTENT_DIR}"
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

labrador_add_material(ManaClub handheld_lcd SOURCE shaders/handheld_lcd.hlsl)

if(TARGET ManaClub_content)
    add_dependencies(ManaClub_content manaclub_stage_content)
else()
    add_dependencies(ManaClub manaclub_stage_content)
endif()

labrador_bundle_web(ManaClub
    OUTPUT_DIR "${CMAKE_BINARY_DIR}/web-dist/manaclub"
    HAS_PRELOAD_DATA
    EXTRA_FILES
        "manifest.webmanifest=${CMAKE_CURRENT_SOURCE_DIR}/web/manifest.webmanifest"
        "sw.js=${CMAKE_CURRENT_SOURCE_DIR}/web/sw.js"
        "icon-192.png=${CMAKE_CURRENT_SOURCE_DIR}/web/icons/icon-192.png"
        "icon-512.png=${CMAKE_CURRENT_SOURCE_DIR}/web/icons/icon-512.png"
        "apple-touch-icon.png=${CMAKE_CURRENT_SOURCE_DIR}/web/icons/apple-touch-icon.png"
)
