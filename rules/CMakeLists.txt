add_library(ManaClubRules STATIC
    mana.cpp
    card.cpp
    match.cpp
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
