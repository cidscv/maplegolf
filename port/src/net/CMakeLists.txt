# Online play: the session, which carries every player's controllers to the
# others, and its messages, which the relay server is to share
add_library(mg64_net_protocol STATIC net_protocol.c)
target_include_directories(mg64_net_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(mg64_net_protocol PRIVATE mg64_port_warnings)

add_library(mg64_netplay STATIC netplay.c)
target_link_libraries(mg64_netplay
    PUBLIC mg64_net_protocol
    PRIVATE SDL3::SDL3 mg64_enet mg64_port_warnings
)
