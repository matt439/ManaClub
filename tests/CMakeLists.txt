if(COMMAND labrador_find_package)
    labrador_find_package(doctest)
else()
    find_package(doctest CONFIG REQUIRED)
endif()

add_test(
    NAME ManaClubLayerIncludeWall
    COMMAND "${CMAKE_COMMAND}"
        "-DREPO_DIR=${CMAKE_SOURCE_DIR}"
        -P "${CMAKE_SOURCE_DIR}/cmake/check_layer_includes.cmake"
)

add_executable(ManaClubRulesTests
    doctest_main.cpp
    rules_core_tests.cpp
    rules_combat_tests.cpp
    rules_mechanics_tests.cpp
    rules_ai_soak_tests.cpp
)
target_link_libraries(ManaClubRulesTests PRIVATE
    ManaClubRules
    doctest::doctest
    labrador_settings
    labrador_strict_warnings
)
if(COMMAND manaclub_enable_clang_tidy)
    manaclub_enable_clang_tidy(ManaClubRulesTests)
endif()
add_test(NAME ManaClubRulesTests COMMAND ManaClubRulesTests)

add_executable(ManaClubWorldTests
    doctest_main.cpp
    world_campaign_tests.cpp
    world_modes_tests.cpp
    world_pack_lint_tests.cpp
)
target_link_libraries(ManaClubWorldTests PRIVATE
    ManaClubWorld
    doctest::doctest
    labrador_settings
    labrador_strict_warnings
)
if(COMMAND manaclub_enable_clang_tidy)
    manaclub_enable_clang_tidy(ManaClubWorldTests)
endif()
add_test(NAME ManaClubWorldTests COMMAND ManaClubWorldTests)

add_executable(ManaClubPackLoaderTests
    doctest_main.cpp
    pack_loader_core_tests.cpp
    save_io_tests.cpp
    resume_io_tests.cpp
)
target_link_libraries(ManaClubPackLoaderTests PRIVATE
    ManaClubPackLoader
    doctest::doctest
    labrador_settings
    labrador_strict_warnings
)
if(COMMAND manaclub_enable_clang_tidy)
    manaclub_enable_clang_tidy(ManaClubPackLoaderTests)
endif()
add_test(NAME ManaClubPackLoaderTests COMMAND ManaClubPackLoaderTests)

add_executable(ManaClubAdversarialFuzzTests
    adversarial_fuzz_tests.cpp
    fuzz_common.cpp
)
target_link_libraries(ManaClubAdversarialFuzzTests PRIVATE
    ManaClubCore
    ManaClubPackLoader
    ManaClubWorld
    ManaClubRules
    doctest::doctest
    labrador_settings
    labrador_strict_warnings
)
target_compile_definitions(ManaClubAdversarialFuzzTests PRIVATE
    MANACLUB_FUZZ_ZIP_IMPORT=1
)
if(COMMAND manaclub_enable_clang_tidy)
    manaclub_enable_clang_tidy(ManaClubAdversarialFuzzTests)
endif()
add_test(NAME ManaClubAdversarialFuzzTests COMMAND ManaClubAdversarialFuzzTests)

add_executable(ManaClubGameTests
    doctest_main.cpp
    game_session_io_tests.cpp
    game_input_theme_tests.cpp
    game_duel_ui_tests.cpp
    game_world_ui_tests.cpp
)
target_link_libraries(ManaClubGameTests PRIVATE
    ManaClubCore
    doctest::doctest
    labrador_settings
    labrador_strict_warnings
)
if(COMMAND manaclub_enable_clang_tidy)
    manaclub_enable_clang_tidy(ManaClubGameTests)
endif()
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
    add_executable(ManaClubStudioCoreTests
        doctest_main.cpp
        studio_core_tests.cpp
    )
    target_link_libraries(ManaClubStudioCoreTests PRIVATE
        ManaClubStudioCoreLib
        doctest::doctest
        labrador_settings
        labrador_strict_warnings
    )
    target_compile_definitions(ManaClubStudioCoreTests PRIVATE
        MANACLUB_DEMO_PACK_DIR="${MANACLUB_SOURCE_CONTENT_DIR}/packs/demo"
    )
    if(COMMAND manaclub_enable_clang_tidy)
        manaclub_enable_clang_tidy(ManaClubStudioCoreTests)
    endif()
    add_test(NAME ManaClubStudioCoreTests COMMAND ManaClubStudioCoreTests)
    add_executable(ManaClubStatesTests
        game_states_tests.cpp
    )
    target_link_libraries(ManaClubStatesTests PRIVATE
        ManaClubStates
        ManaClubCore
        ManaClubPackLoader
        ManaClubWorld
        ManaClubRules
        LabradorEngine
        doctest::doctest
        labrador_settings
        labrador_strict_warnings
    )
    target_compile_definitions(ManaClubStatesTests PRIVATE
        MANACLUB_DEMO_PACK_DIR="${MANACLUB_SOURCE_CONTENT_DIR}/packs/demo"
    )
    if(COMMAND manaclub_enable_clang_tidy)
        manaclub_enable_clang_tidy(ManaClubStatesTests)
    endif()
    add_test(NAME ManaClubStatesTests COMMAND ManaClubStatesTests)
    if(NOT LABRADOR_RENDER_BACKEND STREQUAL "null" AND MANACLUB_ACTIVE_PACK STREQUAL "demo")
        add_test(
            NAME ManaClubGoldenTests
            COMMAND $<TARGET_FILE:ManaClub> --golden-check --golden-dir "${CMAKE_SOURCE_DIR}/tests/golden"
        )
    endif()
    if(MANACLUB_FUZZERS)
        if(NOT MANACLUB_SANITIZERS)
            message(FATAL_ERROR
                "MANACLUB_FUZZERS requires MANACLUB_SANITIZERS=ON so all fuzzed "
                "libraries receive ASan/UBSan and libFuzzer coverage instrumentation.")
        endif()
        foreach(fuzzed_lib IN ITEMS ManaClubRules ManaClubWorld ManaClubPackLoader ManaClubCore LabradorEngine)
            if(TARGET "${fuzzed_lib}")
                target_compile_options("${fuzzed_lib}" PRIVATE -fsanitize=fuzzer-no-link)
            endif()
        endforeach()
        function(manaclub_add_fuzzer target_name source_file corpus_name)
            add_executable("${target_name}"
                "${source_file}"
                fuzz_common.cpp
            )
            target_compile_definitions("${target_name}" PRIVATE
                MANACLUB_DEMO_PACK_DIR="${MANACLUB_SOURCE_CONTENT_DIR}/packs/demo"
            )
            target_link_libraries("${target_name}" PRIVATE
                ManaClubPackLoader
                ManaClubWorld
                ManaClubRules
                labrador_settings
                labrador_strict_warnings
            )
            if(COMMAND manaclub_enable_clang_tidy)
                manaclub_enable_clang_tidy("${target_name}")
            endif()
            target_compile_options("${target_name}" PRIVATE -fsanitize=fuzzer)
            target_link_options("${target_name}" PRIVATE -fsanitize=fuzzer)
            set(fuzz_work_dir "${CMAKE_CURRENT_BINARY_DIR}/fuzz_work/${corpus_name}")
            file(MAKE_DIRECTORY "${fuzz_work_dir}")
            add_test(
                NAME "${target_name}Smoke"
                COMMAND "${target_name}"
                    -runs=256
                    -max_total_time=15
                    "${fuzz_work_dir}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/fuzz_corpus/${corpus_name}"
            )
        endfunction()

        manaclub_add_fuzzer(ManaClubFuzzDeckCode fuzz_deck_code.cpp deck_code)
        manaclub_add_fuzzer(ManaClubFuzzSaveIo fuzz_save_io.cpp save_io)
        manaclub_add_fuzzer(ManaClubFuzzResumeIo fuzz_resume_io.cpp resume_io)
        manaclub_add_fuzzer(ManaClubFuzzPackLoader fuzz_pack_loader.cpp pack_loader)
        manaclub_add_fuzzer(ManaClubFuzzMatchReplay fuzz_match_replay.cpp match_replay)
        manaclub_add_fuzzer(ManaClubFuzzZipImport fuzz_zip_import.cpp zip_import)
        target_compile_definitions(ManaClubFuzzZipImport PRIVATE
            MANACLUB_FUZZ_ZIP_IMPORT=1
        )
        target_link_libraries(ManaClubFuzzZipImport PRIVATE
            ManaClubCore
        )
    endif()
endif()
