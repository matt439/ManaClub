add_library(ManaClubRules STATIC
    compact_sort.cpp
    mana.cpp
    card.cpp
    catalog.cpp
    match_setup.cpp
    match_queries.cpp
    match_mana.cpp
    match_targeting.cpp
    match_effects.cpp
    match_stack.cpp
    match_combat_sba.cpp
    match_commands.cpp
    ai_eval.cpp
    ai_combat.cpp
    ai_targeting.cpp
    ai_decision.cpp
    ai_ismcts.cpp
    coach.cpp
)
target_include_directories(ManaClubRules PUBLIC
    "${CMAKE_SOURCE_DIR}"
)
target_link_libraries(ManaClubRules
    PUBLIC
        labrador_settings
    PRIVATE
        labrador_strict_warnings
)
if(MANACLUB_ENABLE_PCH AND NOT MANACLUB_CLANG_TIDY_CMD)
    target_precompile_headers(ManaClubRules PRIVATE
        <algorithm>
        <array>
        <cstddef>
        <cstdint>
        <memory>
        <optional>
        <span>
        <string>
        <string_view>
        <unordered_map>
        <variant>
        <vector>
    )
endif()
if(COMMAND manaclub_enable_clang_tidy)
    manaclub_enable_clang_tidy(ManaClubRules)
endif()
