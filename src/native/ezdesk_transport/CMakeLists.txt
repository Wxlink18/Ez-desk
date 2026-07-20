add_library(
    ezdesk_transport
    STATIC
        include/ezdesk/transport/h264_rtp.hpp
        include/ezdesk/transport/adaptive_controller.hpp
        include/ezdesk/transport/network_impairment.hpp
        include/ezdesk/transport/network_stats.hpp
        include/ezdesk/transport/media_adaptation.hpp
        include/ezdesk/transport/rtcp.hpp
        include/ezdesk/transport/rtp_packet.hpp
        include/ezdesk/transport/sender_feedback.hpp
        include/ezdesk/transport/transport_status.hpp
        include/ezdesk/transport/udp_channel.hpp
        include/ezdesk/transport/webrtc_session.hpp
        src/h264_rtp.cpp
        src/adaptive_controller.cpp
        src/network_impairment.cpp
        src/media_adaptation.cpp
        src/rtcp.cpp
        src/rtp_packet.cpp
        src/sender_feedback.cpp
        src/udp_channel.cpp)
        
if(EZDESK_ENABLE_WEBRTC)
    target_sources(ezdesk_transport PRIVATE src/webrtc_session.cpp)
    target_link_libraries(ezdesk_transport PUBLIC datachannel)
    target_compile_definitions(ezdesk_transport PUBLIC EZDESK_HAS_WEBRTC=1)
endif()

target_include_directories(ezdesk_transport PUBLIC include)
target_link_libraries(ezdesk_transport PUBLIC ws2_32)
ezdesk_configure_cpp_target(ezdesk_transport)
