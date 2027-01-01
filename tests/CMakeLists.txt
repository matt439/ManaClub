if(COMMAND labrador_find_package)
    labrador_find_package(doctest)
else()
    find_package(doctest CONFIG REQUIRED)
endif()

add_executable(ManaClubRulesTests
    rules_tests.cpp
)
target_link_libraries(ManaClubRulesTests PRIVATE
    ManaClubRules
    doctest::doctest
    labrador_settings
    labrador_strict_warnings
)
add_test(NAME ManaClubRulesTests COMMAND ManaClubRulesTests)

add_executable(ManaClubWorldTests
    world_tests.cpp
)
target_link_libraries(ManaClubWorldTests PRIVATE
    ManaClubWorld
    doctest::doctest
    labrador_settings
    labrador_strict_warnings
)
add_test(NAME ManaClubWorldTests COMMAND ManaClubWorldTests)

add_executable(ManaClubPackLoaderTests
    pack_loader_tests.cpp
)
target_link_libraries(ManaClubPackLoaderTests PRIVATE
    ManaClubPackLoader
    doctest::doctest
    labrador_settings
    labrador_strict_warnings
)
add_test(NAME ManaClubPackLoaderTests COMMAND ManaClubPackLoaderTests)

add_executable(ManaClubGameTests
    game_tests.cpp
)
target_link_libraries(ManaClubGameTests PRIVATE
    ManaClubCore
    doctest::doctest
    labrador_settings
    labrador_strict_warnings
)
add_test(NAME ManaClubGameTests COMMAND ManaClubGameTests)

if(EMSCRIPTEN)
    file(GLOB_RECURSE manaclub_demo_pack_inputs CONFIGURE_DEPENDS LIST_DIRECTORIES false
        "${MANACLUB_SOURCE_CONTENT_DIR}/packs/demo/*"
    )
    target_link_options(ManaClubRulesTests PRIVATE -sENVIRONMENT=node)
    target_link_options(ManaClubWorldTests PRIVATE -sENVIRONMENT=node)
    target_link_options(ManaClubPackLoaderTests PRIVATE
        -sENVIRONMENT=node
        "SHELL:--embed-file \"${MANACLUB_SOURCE_CONTENT_DIR}/packs/demo@/packs/demo\""
    )
    add_dependencies(ManaClubPackLoaderTests manaclub_stage_content)
    set_property(TARGET ManaClubPackLoaderTests APPEND PROPERTY LINK_DEPENDS
        ${manaclub_demo_pack_inputs}
        "${MANACLUB_STAGED_CONTENT_DIR}/.stage.stamp"
    )
    target_compile_definitions(ManaClubPackLoaderTests PRIVATE
        MANACLUB_DEMO_PACK_DIR="/packs/demo"
        MANACLUB_EXTRA_PACKS_DIR=""
    )
    target_link_options(ManaClubGameTests PRIVATE
        -sENVIRONMENT=node
        "SHELL:--embed-file \"${MANACLUB_SOURCE_CONTENT_DIR}/packs/demo@/packs/demo\""
    )
    add_dependencies(ManaClubGameTests manaclub_stage_content)
    set_property(TARGET ManaClubGameTests APPEND PROPERTY LINK_DEPENDS
        ${manaclub_demo_pack_inputs}
        "${MANACLUB_STAGED_CONTENT_DIR}/.stage.stamp"
    )
    target_compile_definitions(ManaClubGameTests PRIVATE
        MANACLUB_DEMO_PACK_DIR="/packs/demo"
    )
else()
    target_compile_definitions(ManaClubPackLoaderTests PRIVATE
        MANACLUB_DEMO_PACK_DIR="${MANACLUB_SOURCE_CONTENT_DIR}/packs/demo"
        MANACLUB_EXTRA_PACKS_DIR="${MANACLUB_EXTRA_PACKS_DIR}"
    )
    target_compile_definitions(ManaClubGameTests PRIVATE
        MANACLUB_DEMO_PACK_DIR="${MANACLUB_SOURCE_CONTENT_DIR}/packs/demo"
    )
endif()
