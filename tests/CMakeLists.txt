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

add_executable(ManaClubAdversarialFuzzTests
    adversarial_fuzz_tests.cpp
)
target_link_libraries(ManaClubAdversarialFuzzTests PRIVATE
    ManaClubPackLoader
    ManaClubWorld
    ManaClubRules
    doctest::doctest
    labrador_settings
    labrador_strict_warnings
)
add_test(NAME ManaClubAdversarialFuzzTests COMMAND ManaClubAdversarialFuzzTests)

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
    target_link_options(ManaClubAdversarialFuzzTests PRIVATE
        -sENVIRONMENT=node
        "SHELL:--embed-file \"${MANACLUB_SOURCE_CONTENT_DIR}/packs/demo@/packs/demo\""
    )
    add_dependencies(ManaClubAdversarialFuzzTests manaclub_stage_content)
    set_property(TARGET ManaClubAdversarialFuzzTests APPEND PROPERTY LINK_DEPENDS
        ${manaclub_demo_pack_inputs}
        "${MANACLUB_STAGED_CONTENT_DIR}/.stage.stamp"
    )
    target_compile_definitions(ManaClubAdversarialFuzzTests PRIVATE
        MANACLUB_DEMO_PACK_DIR="/packs/demo"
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
    target_compile_definitions(ManaClubAdversarialFuzzTests PRIVATE
        MANACLUB_DEMO_PACK_DIR="${MANACLUB_SOURCE_CONTENT_DIR}/packs/demo"
    )
    target_compile_definitions(ManaClubGameTests PRIVATE
        MANACLUB_DEMO_PACK_DIR="${MANACLUB_SOURCE_CONTENT_DIR}/packs/demo"
    )
    if(MANACLUB_FUZZERS)
        add_executable(ManaClubParserFuzzer
            adversarial_fuzz_tests.cpp
        )
        target_compile_definitions(ManaClubParserFuzzer PRIVATE
            MANACLUB_LIBFUZZER_HARNESS=1
            MANACLUB_DEMO_PACK_DIR="${MANACLUB_SOURCE_CONTENT_DIR}/packs/demo"
        )
        target_link_libraries(ManaClubParserFuzzer PRIVATE
            ManaClubPackLoader
            ManaClubWorld
            ManaClubRules
            labrador_settings
            labrador_strict_warnings
        )
        if(MANACLUB_SANITIZERS)
            target_compile_options(ManaClubParserFuzzer PRIVATE -fsanitize=fuzzer)
            target_link_options(ManaClubParserFuzzer PRIVATE -fsanitize=fuzzer)
        else()
            target_compile_options(ManaClubParserFuzzer PRIVATE
                -fsanitize=fuzzer,address,undefined
                -fno-omit-frame-pointer
                -fno-sanitize-recover=all
            )
            target_link_options(ManaClubParserFuzzer PRIVATE
                -fsanitize=fuzzer,address,undefined
            )
        endif()
        add_test(
            NAME ManaClubParserFuzzerSmoke
            COMMAND ManaClubParserFuzzer -runs=256 -max_total_time=15
        )
    endif()
endif()
