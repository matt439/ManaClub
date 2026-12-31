add_library(ManaClubWorld STATIC
    club.cpp
    pack.cpp
    campaign.cpp
    tournament.cpp
    puzzle.cpp
    limited.cpp
    deck_code.cpp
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
