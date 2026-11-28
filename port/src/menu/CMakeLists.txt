# The settings menu, drawn with Dear ImGui over the game's frames. Its
# interface is C, with settings of its own, so that the platform's C and the
# game's N64 headers stay out of the C++.
add_library(mg64_settings_menu STATIC settings_menu.cpp)
target_include_directories(mg64_settings_menu PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(mg64_settings_menu
    PUBLIC SDL3::SDL3
    PRIVATE mg64_imgui
)
