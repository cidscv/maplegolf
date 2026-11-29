# Online play: the session, which carries every player's controllers to the
# others, its messages, and the links that carry them, straight between the
# games or through the relay server, whose messages it shares with
# port/relay
add_library(mg64_net_protocol STATIC net_protocol.c)
target_include_directories(mg64_net_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(mg64_net_protocol PRIVATE mg64_port_warnings)

add_library(mg64_relay_protocol STATIC relay_protocol.c)
target_include_directories(mg64_relay_protocol PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(mg64_relay_protocol PRIVATE mg64_port_warnings)

add_library(mg64_netplay STATIC netplay.c net_link.c)
target_link_libraries(mg64_netplay
    PUBLIC mg64_net_protocol mg64_relay_protocol
    PRIVATE SDL3::SDL3 mg64_enet mg64_port_warnings
)
