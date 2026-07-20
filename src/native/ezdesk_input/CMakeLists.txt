add_library(
    ezdesk_input
    STATIC
        include/ezdesk/input/input_codec.hpp
        include/ezdesk/input/input_event.hpp
        include/ezdesk/input/input_session.hpp
        include/ezdesk/input/input_status.hpp
        include/ezdesk/input/windows_input_sink.hpp
        src/input_codec.cpp
        src/input_session.cpp
        src/windows_input_sink.cpp)

target_include_directories(ezdesk_input PUBLIC include)
target_link_libraries(ezdesk_input PRIVATE user32)
ezdesk_configure_cpp_target(ezdesk_input)
