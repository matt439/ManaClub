add_library(ManaClubWorld STATIC
    club.cpp
    pack.cpp
    campaign.cpp
    tournament.cpp
    puzzle.cpp
    limited.cpp
    deck_code.cpp
    achievements.cpp
    bounties.cpp
    modifiers.cpp
    spire.cpp
    narrative.cpp
    localization.cpp
)
target_include_directories(ManaClubWorld PUBLIC
    "${CMAKE_SOURCE_DIR}"
)
target_link_libraries(ManaClubWorld
    PUBLIC
        ManaClubRules
        labrador_settings
    PRIVATE
        labrador_strict_warnings
)
if(MANACLUB_ENABLE_PCH AND NOT MANACLUB_CLANG_TIDY_CMD)
    target_precompile_headers(ManaClubWorld PRIVATE
        <algorithm>
        <array>
        <cstddef>
        <cstdint>
        <map>
        <memory>
        <optional>
        <string>
        <string_view>
        <variant>
        <vector>
    )
endif()
if(COMMAND manaclub_enable_clang_tidy)
    manaclub_enable_clang_tidy(ManaClubWorld)
endif()
