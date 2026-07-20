add_library(ezdesk_media STATIC)

target_sources(
    ezdesk_media
    PRIVATE
        src/codec_catalog.cpp
        src/d3d11_color_converter.cpp
        src/d3d11_video_renderer.cpp
        src/h264_codec.cpp
        src/hardware_h264_encoder.cpp
        src/video_encoder.cpp
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS include
        FILES
            include/ezdesk/media/codec_catalog.hpp
            include/ezdesk/media/d3d11_color_converter.hpp
            include/ezdesk/media/d3d11_video_renderer.hpp
            include/ezdesk/media/h264_codec.hpp
            include/ezdesk/media/hardware_h264_encoder.hpp
            include/ezdesk/media/latest_frame_queue.hpp
            include/ezdesk/media/media_status.hpp
            include/ezdesk/media/video_encoder.hpp)

target_include_directories(ezdesk_media PUBLIC include)
target_link_libraries(
    ezdesk_media
    PRIVATE
        d3d11
        dxgi
        mf
        mfplat
        mfuuid
        ole32
        wmcodecdspuuid)
set_target_properties(ezdesk_media PROPERTIES POSITION_INDEPENDENT_CODE ON)

ezdesk_configure_cpp_target(ezdesk_media)
