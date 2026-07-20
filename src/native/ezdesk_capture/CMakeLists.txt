add_library(ezdesk_capture STATIC)

target_sources(
    ezdesk_capture
    PRIVATE
        src/desktop_duplication_capture.cpp
        src/display_enumerator.cpp
        src/display_selector.cpp
        src/dxgi_display.hpp
    PUBLIC
        FILE_SET HEADERS
        BASE_DIRS include
        FILES
            include/ezdesk/capture/capture_status.hpp
            include/ezdesk/capture/desktop_duplication_capture.hpp
            include/ezdesk/capture/display.hpp
            include/ezdesk/capture/display_selector.hpp)

target_include_directories(ezdesk_capture PUBLIC include)
target_link_libraries(ezdesk_capture PUBLIC ezdesk_core PRIVATE d3d11 dxgi user32)
set_target_properties(ezdesk_capture PROPERTIES POSITION_INDEPENDENT_CODE ON)

ezdesk_configure_cpp_target(ezdesk_capture)
