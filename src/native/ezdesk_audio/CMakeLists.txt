add_library(ezdesk_audio STATIC)

target_sources(
    ezdesk_audio
    PRIVATE
        src/opus_codec.cpp
        src/wasapi_loopback_capture.cpp
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS include
        FILES
            include/ezdesk/audio/audio_status.hpp
            include/ezdesk/audio/opus_codec.hpp
            include/ezdesk/audio/wasapi_loopback_capture.hpp)

target_include_directories(ezdesk_audio PUBLIC include)
target_link_libraries(ezdesk_audio PUBLIC Opus::opus PRIVATE avrt ole32 uuid)
set_target_properties(ezdesk_audio PROPERTIES POSITION_INDEPENDENT_CODE ON)
ezdesk_configure_cpp_target(ezdesk_audio)
