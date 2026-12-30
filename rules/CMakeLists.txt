add_library(ManaClubRules STATIC
    mana.cpp
    card.cpp
    catalog.cpp
    match.cpp
    ai.cpp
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
